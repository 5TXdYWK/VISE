#include <vise/text_messages.hpp>

#include <array>
#include <cstring>
#include <limits>
#include <string_view>
#include <utility>

namespace vise::core {
namespace {

namespace sh = script_heap;
namespace tm = text_message_tables;
namespace sv = text_message_save;

constexpr uint64_t list_bytes = 0x20u;
constexpr uint64_t item_bytes = 4u;
// Element classes of 24-byte arrays told apart in one search of the heap.
constexpr std::size_t max_entry_classes = 512u;
// Objects that look like the holder of the saved slots, in one search.
constexpr std::size_t max_save_holders = 16u;

template <class T>
T load(uint64_t address) noexcept
{
    T value;
    std::memcpy(&value, reinterpret_cast<const void*>(static_cast<uintptr_t>(address)),
                sizeof(value));
    return value;
}

template <class T>
void store(uint64_t address, T value) noexcept
{
    std::memcpy(reinterpret_cast<void*>(static_cast<uintptr_t>(address)), &value, sizeof(value));
}

uint64_t address_of(const void* object) noexcept
{
    return static_cast<uint64_t>(reinterpret_cast<uintptr_t>(object));
}

// The part of the script heap that one call reads: [base, end).
struct Heap {
    uint64_t base = 0u;
    uint64_t end = 0u;

    bool holds(uint64_t address, uint64_t bytes) const noexcept
    {
        return address >= base && address <= end && bytes <= end - address;
    }
};

// A thread as the engine's tables describe it: its hash, the version of the
// data, how many slots a save has and which of them are the thread's.
struct Thread {
    uint32_t hash = 0u;
    int32_t version = 0;
    uint32_t save_slots = 0u;
    uint32_t first_slot = 0u;
    uint32_t slot_count = 0u;
};

// The thread a message belongs to, from the engine's tables. Not `ok` when
// they do not have the message, or do not say where its thread is saved.
struct TableRead {
    const TextMessagesGame* game = nullptr;
    uint32_t message = 0u;
    Thread thread{};
    bool ok = false;
};

// The hash of the thread the tables at `root` give the message; 0 for none.
uint32_t thread_of(uint64_t root, uint32_t message)
{
    const uint32_t groups = load<uint32_t>(root + tm::groups);
    const uint64_t data = load<uint64_t>(root + tm::group_data);
    if (groups == 0u || groups > tm::max_groups || (groups & (groups - 1u)) != 0u || data == 0u)
        return 0u;
    // The game's own lookup: a slot's control byte is the low 7 bits of its
    // key, or has the top bit set when the slot is free. A message sits in its
    // home group or, when that was full, in one after it, so the search ends
    // at the first group with a free slot.
    const auto control = static_cast<uint8_t>(message & 0x7Fu);
    for (uint32_t probe = 0; probe < groups; ++probe) {
        const uint32_t index = ((message >> 7) + probe) & (groups - 1u);
        const uint64_t group = data + uint64_t{index} * tm::group_size;
        bool has_free_slot = false;
        for (std::size_t slot = 0; slot < tm::slots_per_group; ++slot) {
            const uint8_t byte = load<uint8_t>(group + slot);
            has_free_slot = has_free_slot || (byte & 0x80u) != 0u;
            if (byte != control)
                continue;
            const uint64_t record = group + tm::slots_per_group + slot * tm::slot_size;
            if (load<uint32_t>(record) != message ||
                load<uint32_t>(record + tm::slot_message) != message)
                continue;
            return load<uint32_t>(record + tm::slot_thread);
        }
        if (has_free_slot)
            return 0u;
    }
    return 0u;
}

void tables_thunk(void* user)
{
    auto& read = *static_cast<TableRead*>(user);
    const uint64_t root = address_of(*read.game->tables);
    if (root == 0u)
        return;
    Thread thread{};
    thread.hash = thread_of(root, read.message);
    if (thread.hash == 0u)
        return;
    thread.version = load<int32_t>(root + tm::version);
    const int32_t save_slots = load<int32_t>(root + tm::save_slots);
    const uint64_t records = load<uint64_t>(root + tm::thread_data);
    const uint16_t count = load<uint16_t>(root + tm::thread_count);
    if (save_slots <= 0 || save_slots > tm::max_save_slots || records == 0u)
        return;
    // The thread's own record, and only one: it says which slots of a save
    // are the thread's.
    int32_t first = 0;
    int32_t slots = 0;
    uint32_t matches = 0u;
    for (uint16_t i = 0; i < count; ++i) {
        const uint64_t record = records + uint64_t{i} * tm::thread_entry_size;
        if (load<uint32_t>(record + tm::thread_key) != thread.hash)
            continue;
        if (load<uint32_t>(record + tm::thread_hash) != thread.hash)
            return;
        first = load<int32_t>(record + tm::thread_first_slot);
        slots = load<int32_t>(record + tm::thread_slot_count);
        ++matches;
    }
    if (matches != 1u || first < 0 || slots <= 0 || first > save_slots - slots)
        return;
    thread.save_slots = static_cast<uint32_t>(save_slots);
    thread.first_slot = static_cast<uint32_t>(first);
    thread.slot_count = static_cast<uint32_t>(slots);
    read.thread = thread;
    read.ok = true;
}

// One element class of the heap's arrays of dictionary-entry size, and the
// arrays that have it.
struct EntryClass {
    uint64_t element_class = 0u;
    uint64_t first_array = 0u;
    uint32_t arrays = 0u;
};

// An object that looks like what holds the saved slots: the version of the
// data, then an array of slot-sized things as long as a save.
struct SaveHolder {
    uint64_t holder_class = 0u;
    uint64_t slots = 0u;         // the array
    uint64_t element_class = 0u; // what the array holds
};

struct Scan {
    const TextMessagesGame* game = nullptr;
    Heap heap{};
    int32_t version = 0;
    uint32_t save_slots = 0u;
    std::array<EntryClass, max_entry_classes> classes{};
    std::size_t count = 0u;
    std::array<SaveHolder, max_save_holders> holders{};
    std::size_t holder_count = 0u;
    bool too_many = false;
};

// Notes `at` when it looks like the holder of the saved slots. False when
// there are more of those than a search keeps.
bool note_save_holder(Scan& scan, uint64_t at, uint64_t array_type)
{
    const Heap& heap = scan.heap;
    if (load<int32_t>(at + sv::owner_version) != scan.version)
        return true;
    const uint64_t slots = load<uint64_t>(at + sv::owner_slots);
    if ((slots & 7u) != 0u || !heap.holds(slots, sh::array_elements) ||
        load<uint64_t>(slots) != array_type ||
        load<uint64_t>(slots + sh::array_element_size) != sv::slot_size)
        return true;
    const uint32_t length = load<uint32_t>(slots + sh::array_length);
    if (length != scan.save_slots || load<uint32_t>(slots + sh::array_capacity) < length ||
        !heap.holds(slots, sh::array_elements + uint64_t{length} * sv::slot_size))
        return true;
    if (scan.holder_count == scan.holders.size())
        return false;
    scan.holders[scan.holder_count++] =
        SaveHolder{load<uint64_t>(at), slots, load<uint64_t>(slots + sh::array_element_class)};
    return true;
}

void scan_thunk(void* user)
{
    auto& scan = *static_cast<Scan*>(user);
    const Heap& heap = scan.heap;
    const uint64_t array_type = address_of(scan.game->array_type);
    // A holder of saved slots is shorter than an array's header: the scan
    // goes on as long as one fits, so one at the very end is counted too.
    for (uint64_t at = (heap.base + 7u) & ~uint64_t{7u}; heap.holds(at, sv::owner_bytes);
         at += 8u) {
        if (load<uint64_t>(at) != array_type) {
            if (!note_save_holder(scan, at, array_type)) {
                scan.too_many = true;
                return;
            }
            continue;
        }
        if (!heap.holds(at, sh::array_elements))
            continue;
        if (load<uint64_t>(at + sh::array_element_size) != sh::entry_size)
            continue;
        const uint32_t length = load<uint32_t>(at + sh::array_length);
        const uint32_t capacity = load<uint32_t>(at + sh::array_capacity);
        if (length > capacity ||
            !heap.holds(at, sh::array_elements + uint64_t{capacity} * sh::entry_size))
            continue;
        const uint64_t element_class = load<uint64_t>(at + sh::array_element_class);
        std::size_t i = 0u;
        while (i < scan.count && scan.classes[i].element_class != element_class)
            ++i;
        if (i == scan.count) {
            if (scan.count == scan.classes.size()) {
                scan.too_many = true;
                return;
            }
            scan.classes[scan.count++] = EntryClass{element_class, at, 0u};
        }
        ++scan.classes[i].arrays;
    }
}

struct ClassRead {
    uint64_t class_record = 0u;
    uint64_t type_id = 0u;
};

void class_thunk(void* user)
{
    auto& read = *static_cast<ClassRead*>(user);
    read.type_id = load<uint64_t>(read.class_record + sh::class_type_id);
}

// True when `class_record` is a class with this type id. A pointer that leads
// nowhere is simply not that class.
bool class_is(uint64_t class_record, uint64_t type_id) noexcept
{
    if (class_record == 0u || (class_record & 7u) != 0u)
        return false;
    ClassRead read{class_record, 0u};
    return !invoke_guarded(class_thunk, &read).faulted && read.type_id == type_id;
}

// A thread's list and its next saved slot as one look at the heap found them.
struct Found {
    uint64_t list = 0u;
    uint64_t list_class = 0u;
    uint64_t items = 0u;
    uint64_t element_class = 0u;
    uint64_t slot = 0u; // the saved slot of the list's next message
    uint32_t size = 0u;
    int32_t heap = -1; // the heap that owns the list and the saved slots
    bool has_message = false;
};

// The heap that owns `object`, which is `bytes` long: the one whose young
// part it is in, the one whose large-object space the header in front of it
// names (an object too big for a block), or the owner in the header of its
// block. -1 when that is none of the game's heaps.
int32_t owner_of(const TextMessagesGame& game, const Heap& heap, uint64_t object, uint64_t bytes)
{
    std::array<uint64_t, sh::heap_count> heaps{};
    for (std::size_t i = 0; i < heaps.size(); ++i) {
        heaps[i] = address_of(game.heaps[i]);
        if (heaps[i] == 0u)
            return -1;
    }
    const auto checked = [&](std::size_t i) {
        return load<uint32_t>(heaps[i] + sh::heap_index) == i ? static_cast<int32_t>(i) : -1;
    };
    for (std::size_t i = 0; i < heaps.size(); ++i) {
        if (object >= load<uint64_t>(heaps[i] + sh::heap_young_begin) &&
            object < load<uint64_t>(heaps[i] + sh::heap_young_end))
            return checked(i);
    }
    // Too big for a block: the 8 bytes before it say where its header starts,
    // and the header has its size and its heap's large-object space. Nothing
    // in a block looks like that by chance.
    if (heap.holds(object - sh::large_back, sh::large_back)) {
        const uint64_t back = load<uint64_t>(object - sh::large_back);
        if (back >= sh::large_header && back <= sh::large_header_max && (back & 7u) == 0u &&
            heap.holds(object - back, back) &&
            load<uint64_t>(object - back + sh::large_distance) == back &&
            (load<uint64_t>(object - back + sh::large_size) & ~uint64_t{7u}) ==
                ((bytes + 7u) & ~uint64_t{7u})) {
            const uint64_t space = load<uint64_t>(object - back + sh::large_owner);
            for (std::size_t i = 0; i < heaps.size(); ++i) {
                if (space == heaps[i] + sh::large_owner_bias)
                    return checked(i);
            }
            return -1;
        }
    }
    const uint64_t block = object & ~(sh::block_size - 1u);
    if (!heap.holds(block, sh::block_owner + sizeof(uint64_t)))
        return -1;
    const uint64_t owner = load<uint64_t>(block + sh::block_owner) - sh::block_owner_bias;
    for (std::size_t i = 0; i < heaps.size(); ++i) {
        if (heaps[i] == owner)
            return checked(i);
    }
    return -1;
}

struct ListRead {
    const TextMessagesGame* game = nullptr;
    Heap heap{};
    uint64_t entries = 0u;
    uint64_t save = 0u; // the array of saved slots
    Thread thread{};
    uint32_t message = 0u;
    Found found{};
    bool ok = false;
};

// Reads the thread's list out of the dictionary's entries and checks all of
// it but the two classes (see class_is), and that the thread's saved slots
// hold what the list holds, with the next one free.
void list_thunk(void* user)
{
    auto& read = *static_cast<ListRead*>(user);
    const Heap& heap = read.heap;
    const Thread& thread = read.thread;
    const uint32_t entries = load<uint32_t>(read.entries + sh::array_length);
    const auto hash_code = static_cast<int32_t>(thread.hash & 0x7FFFFFFFu);
    Found found{};
    uint32_t matches = 0u;
    for (uint32_t i = 0; i < entries; ++i) {
        const uint64_t entry = read.entries + sh::array_elements + uint64_t{i} * sh::entry_size;
        if (load<uint32_t>(entry + sh::entry_key) != thread.hash ||
            load<int32_t>(entry + sh::entry_hash_code) != hash_code)
            continue;
        found.list = load<uint64_t>(entry + sh::entry_value);
        ++matches;
    }
    if (matches != 1u || (found.list & 7u) != 0u || !heap.holds(found.list, list_bytes))
        return;
    found.list_class = load<uint64_t>(found.list);
    found.items = load<uint64_t>(found.list + sh::list_items);
    found.size = load<uint32_t>(found.list + sh::list_size);

    const uint64_t items = found.items;
    if ((items & 7u) != 0u || !heap.holds(items, sh::array_elements) ||
        load<uint64_t>(items) != address_of(read.game->array_type) ||
        load<uint64_t>(items + sh::array_element_size) != item_bytes)
        return;
    const uint32_t length = load<uint32_t>(items + sh::array_length);
    const uint32_t capacity = load<uint32_t>(items + sh::array_capacity);
    if (length > capacity || capacity > text_message_max_list ||
        !heap.holds(items, sh::array_elements + uint64_t{capacity} * item_bytes) ||
        found.size > length || found.size >= text_message_max_list)
        return;
    found.element_class = load<uint64_t>(items + sh::array_element_class);
    for (uint32_t i = 0; i < found.size; ++i) {
        if (load<uint32_t>(items + sh::array_elements + uint64_t{i} * item_bytes) == read.message)
            found.has_message = true;
    }
    found.heap = owner_of(*read.game, heap, found.list, list_bytes);
    if (found.heap < 0)
        return;

    // The thread's run of saved slots: the list's messages in the list's
    // order, then nothing. The first free one is the next message's. The
    // slots have to be in the list's heap, whose lock is the one held while
    // both are written.
    const uint32_t save_capacity = load<uint32_t>(read.save + sh::array_capacity);
    const uint64_t save_bytes = sh::array_elements + uint64_t{save_capacity} * sv::slot_size;
    if (found.size >= thread.slot_count ||
        owner_of(*read.game, heap, read.save, save_bytes) != found.heap)
        return;
    const uint64_t run =
        read.save + sh::array_elements + uint64_t{thread.first_slot} * sv::slot_size;
    for (uint32_t i = 0; i < thread.slot_count; ++i) {
        const uint64_t slot = run + uint64_t{i} * sv::slot_size;
        if (i >= found.size) {
            if (load<uint64_t>(slot) != 0u)
                return;
        } else if (load<uint32_t>(slot + sv::slot_message) !=
                   load<uint32_t>(items + sh::array_elements + uint64_t{i} * item_bytes)) {
            return;
        }
    }
    found.slot = run + uint64_t{found.size} * sv::slot_size;
    read.found = found;
    read.ok = true;
}

struct HeapCall {
    const TextMessagesGame* game = nullptr;
    // What enter_heap saves and leave_heap puts back; the game uses 8 bytes.
    alignas(8) std::array<int32_t, 4> scope{};
    int32_t heap = 0;
    uint32_t length = 0u;
    void* element_class = nullptr;
    void* array = nullptr;
};

void enter_thunk(void* user)
{
    auto& call = *static_cast<HeapCall*>(user);
    call.game->enter_heap(call.scope.data(), call.heap);
}

void new_array_thunk(void* user)
{
    auto& call = *static_cast<HeapCall*>(user);
    call.array = call.game->new_array(call.length, 0u, call.element_class);
}

void leave_thunk(void* user)
{
    auto& call = *static_cast<HeapCall*>(user);
    call.game->leave_heap(call.scope.data());
}

void lock_thunk(void* user)
{
    static_cast<HeapCall*>(user)->game->lock_heap();
}

void unlock_thunk(void* user)
{
    static_cast<HeapCall*>(user)->game->unlock_heap();
}

struct Write {
    const TextMessagesGame* game = nullptr;
    Heap heap{};
    Found found{};
    uint64_t array = 0u;
    uint32_t message = 0u;
    bool array_as_expected = false;
};

// A saved slot as the game keeps a message that was delivered and read.
uint64_t shown_slot(uint32_t message) noexcept
{
    std::array<unsigned char, sv::slot_size> bytes{};
    const uint32_t state = text_message_shown_state;
    std::memcpy(bytes.data() + sv::slot_message, &message, sizeof(message));
    std::memcpy(bytes.data() + sv::slot_state, &state, sizeof(state));
    uint64_t slot = 0u;
    std::memcpy(&slot, bytes.data(), sizeof(slot));
    return slot;
}

// Fills the new array, fills the message's saved slot and points the list at
// the array. Writes nothing unless the array is what was asked for: in the
// heap, an array of length size + 1 of the list's element class, and not the
// list's own.
void write_thunk(void* user)
{
    auto& write = *static_cast<Write*>(user);
    const TextMessagesGame& game = *write.game;
    const Found& found = write.found;
    const uint64_t array = write.array;
    const uint32_t length = found.size + 1u;
    if ((array & 7u) != 0u || array == found.items ||
        !write.heap.holds(array, sh::array_elements + uint64_t{length} * item_bytes) ||
        load<uint64_t>(array) != address_of(game.array_type) ||
        load<uint32_t>(array + sh::array_length) != length ||
        load<uint32_t>(array + sh::array_capacity) < length ||
        load<uint64_t>(array + sh::array_element_size) != item_bytes ||
        load<uint64_t>(array + sh::array_element_class) != found.element_class)
        return;
    uint8_t* const cards = *game.card_table;
    if (!cards)
        return;
    write.array_as_expected = true;

    std::memcpy(reinterpret_cast<void*>(static_cast<uintptr_t>(array + sh::array_elements)),
                reinterpret_cast<const void*>(
                    static_cast<uintptr_t>(found.items + sh::array_elements)),
                static_cast<std::size_t>(found.size) * item_bytes);
    store<uint32_t>(array + sh::array_elements + uint64_t{found.size} * item_bytes, write.message);

    // The saved slot before the list, in one aligned 8-byte store: the game
    // reads a list's messages with their slots, so the list is never the
    // longer of the two. A slot holds no object and needs no card.
    *reinterpret_cast<volatile uint64_t*>(static_cast<uintptr_t>(found.slot)) =
        shown_slot(write.message);

    // One aligned 8-byte store, then the game's write barrier: a young object
    // stored into the heap marks the card of the field it went into, or the
    // next young collection would not see it.
    const uint64_t slot = found.list + sh::list_items;
    *reinterpret_cast<volatile uint64_t*>(static_cast<uintptr_t>(slot)) = array;
    const uint64_t base = *game.heap_base;
    const uint64_t young = *game.young_base;
    if (array >= young && array - young <= sh::young_last && slot >= base &&
        slot - base < sh::span)
        cards[(slot - base) >> sh::card_shift] = 1u;
    store<uint32_t>(found.list + sh::list_size, length);
}

void disable(TextMessagesNative& native, const char* step, const void* target,
             const FaultReport& report) noexcept
{
    native.disabled.store(true, std::memory_order_release);
    if (native.on_fault)
        native.on_fault(step, target, report);
}

enum class Lookup { found, none, fault };

// Finds the thread's list and its next saved slot from scratch: the heap's
// bounds, the one dictionary of lists and the one holder of saved slots in
// it, the thread's entry, the list, its items and the thread's run of slots.
// `none` when any of it is missing or not as expected; `fault` (the native is
// then off) when reading the heap faulted.
Lookup find_list(TextMessagesNative& native, const Thread& thread, uint32_t message, Heap& heap,
                 Found& out) noexcept
{
    const TextMessagesGame& game = native.game;
    Scan scan{};
    scan.game = &game;
    scan.version = thread.version;
    scan.save_slots = thread.save_slots;
    scan.heap.base = *game.heap_base;
    if (scan.heap.base == 0u ||
        scan.heap.base > std::numeric_limits<uint64_t>::max() - sh::span)
        return Lookup::none;
    scan.heap.end = scan.heap.base + native.readable_from(scan.heap.base, sh::span);
    if (!scan.heap.holds(scan.heap.base, sh::array_elements))
        return Lookup::none;

    const FaultReport scanned = invoke_guarded(scan_thunk, &scan);
    if (scanned.faulted) {
        disable(native, "find", reinterpret_cast<const void*>(
                                    static_cast<uintptr_t>(scan.heap.base)), scanned);
        return Lookup::fault;
    }
    if (scan.too_many)
        return Lookup::none;
    // Exactly one array of the dictionary's entries, or the lists the phone
    // reads cannot be told from others.
    uint64_t entries = 0u;
    uint32_t arrays = 0u;
    for (std::size_t i = 0; i < scan.count; ++i) {
        if (!class_is(scan.classes[i].element_class, text_message_entries_type))
            continue;
        entries = scan.classes[i].first_array;
        arrays += scan.classes[i].arrays;
    }
    if (arrays != 1u)
        return Lookup::none;
    // And exactly one holder of saved slots: a save that was loaded again
    // leaves its old slots behind until the collector has run, held by
    // nothing or by an old holder.
    uint64_t save = 0u;
    uint32_t holders = 0u;
    for (std::size_t i = 0; i < scan.holder_count; ++i) {
        const SaveHolder& holder = scan.holders[i];
        if (!class_is(holder.holder_class, text_message_save_owner_type) ||
            !class_is(holder.element_class, text_message_save_type))
            continue;
        save = holder.slots;
        ++holders;
    }
    if (holders != 1u)
        return Lookup::none;

    ListRead read{};
    read.game = &game;
    read.heap = scan.heap;
    read.entries = entries;
    read.save = save;
    read.thread = thread;
    read.message = message;
    const FaultReport listed = invoke_guarded(list_thunk, &read);
    if (listed.faulted) {
        disable(native, "find", reinterpret_cast<const void*>(static_cast<uintptr_t>(entries)),
                listed);
        return Lookup::fault;
    }
    if (!read.ok || !class_is(read.found.list_class, text_message_list_type) ||
        !class_is(read.found.element_class, text_message_items_type))
        return Lookup::none;
    heap = scan.heap;
    out = read.found;
    return Lookup::found;
}

// Makes the new array in the current heap and puts the list in it with the
// message at its end, and the message in its saved slot. `before` is the
// list as it was found before the heap was entered: only its length and
// classes are used.
vise_status_t grow_list(TextMessagesNative& native, HeapCall& call, const Thread& thread,
                        uint32_t message, const Found& before, bool& added) noexcept
{
    const TextMessagesGame& game = native.game;
    const FaultReport made = invoke_guarded(new_array_thunk, &call);
    if (made.faulted) {
        disable(native, "new_array", reinterpret_cast<const void*>(game.new_array), made);
        return VISE_ERR_INTERNAL;
    }
    if (!call.array)
        return VISE_OK;

    // Making the array can run a collection, and a collection can move the
    // list and the saved slots: nothing found before it is used again.
    Heap heap{};
    Found now{};
    const Lookup again = find_list(native, thread, message, heap, now);
    if (again == Lookup::fault)
        return VISE_ERR_INTERNAL;
    if (again != Lookup::found || now.has_message || now.size != before.size ||
        now.heap != before.heap || now.element_class != before.element_class)
        return VISE_OK;

    Write write{};
    write.game = &game;
    write.heap = heap;
    write.found = now;
    write.array = address_of(call.array);
    write.message = message;
    const FaultReport wrote = invoke_guarded(write_thunk, &write);
    if (wrote.faulted) {
        disable(native, "write", call.array, wrote);
        return VISE_ERR_INTERNAL;
    }
    if (!write.array_as_expected) {
        // Not a fault, but not what the game's function is known to return
        // either: the report says faulted = false.
        disable(native, "new_array", reinterpret_cast<const void*>(game.new_array), wrote);
        return VISE_ERR_INTERNAL;
    }
    added = true;
    return VISE_OK;
}

vise_status_t add_message(TextMessagesNative& native, uint32_t message, bool& added) noexcept
{
    const TextMessagesGame& game = native.game;
    added = false;
    if (message == 0u)
        return VISE_OK;

    TableRead table{};
    table.game = &game;
    table.message = message;
    const FaultReport looked_up = invoke_guarded(tables_thunk, &table);
    if (looked_up.faulted) {
        disable(native, "tables", game.tables, looked_up);
        return VISE_ERR_INTERNAL;
    }
    if (!table.ok)
        return VISE_OK;

    Heap heap{};
    Found before{};
    switch (find_list(native, table.thread, message, heap, before)) {
    case Lookup::fault:
        return VISE_ERR_INTERNAL;
    case Lookup::none:
        return VISE_OK;
    case Lookup::found:
        break;
    }
    if (before.has_message)
        return VISE_OK;

    // The new array has to come from the heap the list is in; that heap is
    // made the current one for as long as it takes, the way the game's own
    // code does around what it makes for scripts.
    HeapCall call{};
    call.game = &game;
    call.heap = before.heap;
    call.length = before.size + 1u;
    call.element_class = reinterpret_cast<void*>(static_cast<uintptr_t>(before.element_class));
    const FaultReport entered = invoke_guarded(enter_thunk, &call);
    if (entered.faulted) {
        disable(native, "enter_heap", reinterpret_cast<const void*>(game.enter_heap), entered);
        return VISE_ERR_INTERNAL;
    }

    // The heap's lock is held from here until the list and the saved slot
    // have changed. The collector waits for it, so the only collection that
    // can move them meanwhile is one that making the array runs itself.
    vise_status_t status = VISE_OK;
    const FaultReport locked = invoke_guarded(lock_thunk, &call);
    if (locked.faulted) {
        disable(native, "lock_heap", reinterpret_cast<const void*>(game.lock_heap), locked);
        status = VISE_ERR_INTERNAL;
    } else {
        status = grow_list(native, call, table.thread, message, before, added);
        const FaultReport unlocked = invoke_guarded(unlock_thunk, &call);
        if (unlocked.faulted) {
            disable(native, "unlock_heap", reinterpret_cast<const void*>(game.unlock_heap),
                    unlocked);
            status = VISE_ERR_INTERNAL;
        }
    }

    // The heap that was current is given back whatever happened in between.
    const FaultReport left = invoke_guarded(leave_thunk, &call);
    if (left.faulted) {
        disable(native, "leave_heap", reinterpret_cast<const void*>(game.leave_heap), left);
        status = VISE_ERR_INTERNAL;
    }
    return status;
}

bool is_set_up(const TextMessagesNative* native) noexcept
{
    return native && native->thread_ready && native->readable_from && native->game.tables &&
           native->game.array_type && native->game.heap_base && native->game.young_base &&
           native->game.card_table && native->game.heaps && native->game.enter_heap &&
           native->game.leave_heap && native->game.new_array && native->game.lock_heap &&
           native->game.unlock_heap;
}

struct HookField {
    std::string_view name;
    uint32_t TextMessagesHook::*member;
};

constexpr HookField hook_fields[] = {
    {"tables", &TextMessagesHook::tables},
    {"array_type", &TextMessagesHook::array_type},
    {"heap_base", &TextMessagesHook::heap_base},
    {"young_base", &TextMessagesHook::young_base},
    {"card_table", &TextMessagesHook::card_table},
    {"heaps", &TextMessagesHook::heaps},
    {"enter_heap", &TextMessagesHook::enter_heap},
    {"leave_heap", &TextMessagesHook::leave_heap},
    {"new_array", &TextMessagesHook::new_array},
    {"lock_heap", &TextMessagesHook::lock_heap},
    {"unlock_heap", &TextMessagesHook::unlock_heap},
};

} // namespace

bool text_messages_from_located(const LocatorResult& located, TextMessagesHook& out)
{
    if (!located.ok)
        return false;
    TextMessagesHook hook{};
    for (const auto& field : hook_fields) {
        const auto rva = located.rva(field.name);
        if (!rva.has_value())
            return false;
        hook.*field.member = *rva;
    }
    out = std::move(hook);
    return true;
}

bool resolve_text_messages(const TextMessagesHook& hook, uint64_t image_base, uint32_t image_size,
                           TextMessagesGame& out) noexcept
{
    if (image_base == 0u || image_size == 0u ||
        image_base > std::numeric_limits<uint64_t>::max() - image_size)
        return false;
    for (const auto& field : hook_fields) {
        const uint32_t rva = hook.*field.member;
        if (rva == 0u || rva >= image_size)
            return false;
    }
    const auto at = [image_base](uint32_t rva) {
        return reinterpret_cast<void*>(static_cast<uintptr_t>(image_base + rva));
    };
    TextMessagesGame game{};
    game.tables = static_cast<void* const*>(at(hook.tables));
    game.array_type = at(hook.array_type);
    game.heap_base = static_cast<const uint64_t*>(at(hook.heap_base));
    game.young_base = static_cast<const uint64_t*>(at(hook.young_base));
    game.card_table = static_cast<uint8_t* const*>(at(hook.card_table));
    game.heaps = static_cast<void* const*>(at(hook.heaps));
    game.enter_heap = reinterpret_cast<void* (*)(void*, int32_t)>(at(hook.enter_heap));
    game.leave_heap = reinterpret_cast<void (*)(void*)>(at(hook.leave_heap));
    game.new_array = reinterpret_cast<void* (*)(uint32_t, uint32_t, void*)>(at(hook.new_array));
    game.lock_heap = reinterpret_cast<void (*)()>(at(hook.lock_heap));
    game.unlock_heap = reinterpret_cast<void (*)()>(at(hook.unlock_heap));
    out = game;
    return true;
}

vise_status_t text_message_add_native(void* user, NativeCallContext& ctx) noexcept
{
    auto* const native = static_cast<TextMessagesNative*>(user);
    if (!is_set_up(native))
        return VISE_ERR_INTERNAL;
    if (native->disabled.load(std::memory_order_acquire))
        return VISE_ERR_UNAVAILABLE;
    if (ctx.arg_count != text_message_add_native_args)
        return VISE_ERR_INVALID_ARG;

    // A hash is 32 bits. A wider value (a call with a 64-bit argument) is not
    // cut down to the message in its low half.
    const uint64_t hash = ctx.arg_u64(0);
    if (hash > std::numeric_limits<uint32_t>::max())
        return VISE_ERR_INVALID_ARG;
    const auto message = static_cast<uint32_t>(hash);
    if (!native->thread_ready())
        return VISE_ERR_UNAVAILABLE;

    std::lock_guard<std::mutex> guard(native->mutex);
    if (native->disabled.load(std::memory_order_acquire))
        return VISE_ERR_UNAVAILABLE;
    bool added = false;
    const vise_status_t status = add_message(*native, message, added);
    if (status == VISE_OK)
        ctx.set_return_u64(added ? 1u : 0u);
    return status;
}

} // namespace vise::core
