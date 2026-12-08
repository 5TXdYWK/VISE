// VISE::_ADD_TEXT_MESSAGE driven with a fake script heap laid out like the
// game's (arrays, lists, a dictionary of lists, blocks owned by one of three
// heaps, objects too big for a block, a card table) and a fake message table
// with the threads' saved slots: the message ends up at the
// end of its thread's list in a new array made in the list's own heap with
// that heap's lock held, the message's saved slot (the next one of the
// thread's run in the save array the game reads) is filled with it, the card
// is marked only for a young array, the lock and the heap are always given
// back, nothing is written when anything about the heap, the list or the
// saved slots is not as expected, and the native turns off after a fault.

#include <vise/text_messages.hpp>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iterator>
#include <string>
#include <vector>

namespace {

using namespace vise::core;
namespace sh = vise::core::script_heap;
namespace tm = vise::core::text_message_tables;
namespace sv = vise::core::text_message_save;

#define CHECK(...)                                                                \
    do {                                                                          \
        if (!(__VA_ARGS__)) {                                                     \
            std::fprintf(stderr, "%s:%d: %s\n", __func__, __LINE__, #__VA_ARGS__); \
            return false;                                                         \
        }                                                                         \
    } while (false)

// Nothing of the fake heap is at address zero. Stopping there also keeps a
// null check a sanitizer puts in front of memcpy from leaving GCC a path that
// copies to address zero, which it then warns about.
inline void* at_address(uint64_t address)
{
    if (address == 0u)
        std::abort();
    return reinterpret_cast<void*>(static_cast<uintptr_t>(address));
}

template <class T>
T get(uint64_t address)
{
    T value{};
    std::memcpy(&value, at_address(address), sizeof(value));
    return value;
}

template <class T>
void put(uint64_t address, T value)
{
    std::memcpy(at_address(address), &value, sizeof(value));
}

// A class as the script runtime lays it out: the type id at +0x10.
struct FakeClass {
    uint64_t unused[2] = {};
    uint64_t type_id = 0;
};

const FakeClass entries_class{{}, text_message_entries_type};
const FakeClass list_class{{}, text_message_list_type};
const FakeClass items_class{{}, text_message_items_type};
const FakeClass save_class{{}, text_message_save_type};
const FakeClass save_owner_class{{}, text_message_save_owner_type};
const FakeClass other_class{{}, 0x1111111111111111ull};

// What every array starts with.
const int fake_array_type = 0;

uint64_t address_of(const void* object)
{
    return static_cast<uint64_t>(reinterpret_cast<uintptr_t>(object));
}

constexpr uint64_t heap_bytes = 0x400000u;  // the fake heap: 4 MiB, the first 2 MiB young
constexpr uint64_t young_bytes = 0x200000u;
constexpr uint64_t block_header = 0x40u;
constexpr std::size_t heap_object_bytes = 0x3990u;
constexpr uint32_t dictionary_capacity = 7u;
constexpr uint32_t table_groups = 4u;
constexpr int32_t data_version = 4150;
constexpr uint32_t save_slots = 32u; // every thread's run of slots, one after the other
constexpr uint32_t thread_room = 8u; // thread records the fake tables have room for
constexpr int32_t lucia_first = 10;  // lucia's run: slots 10 to 15
constexpr int32_t lucia_slots = 6;
constexpr int32_t cal_first = 16; // cal's: 16 and 17
constexpr int32_t cal_slots = 2;
constexpr int32_t unstarted_first = 18;
constexpr int32_t unstarted_slots = 1;

// Threads and messages of the fake game.
constexpr uint32_t lucia = 0xB5A11D21u;
constexpr uint32_t cal = 0x0CA10001u;
constexpr uint32_t unstarted = 0x0BADF00Du; // a thread with messages but no list yet
constexpr uint32_t m1 = 0x10000001u;
constexpr uint32_t m2 = 0x10000002u;
constexpr uint32_t m3 = 0x10000003u;
constexpr uint32_t m4 = 0x10000004u; // lucia's, not delivered
constexpr uint32_t m5 = 0x10000005u; // lucia's, not delivered
constexpr uint32_t c1 = 0x20000001u;
constexpr uint32_t c2 = 0x20000002u; // cal's, not delivered
constexpr uint32_t u1 = 0x30000001u; // unstarted's

enum class Alloc { young, old, null, wrong_length, outside };
// Where the save array is: as an object too big for a block (what it is in
// the game), in a block, or in the young part.
enum class Place { large, block, young };

struct Fake {
    std::vector<std::byte> heap_store;
    uint64_t base = 0;
    std::vector<uint8_t> cards;
    uint8_t* card_table = nullptr;
    uint64_t heap_base_value = 0;
    uint64_t young_base_value = 0;
    std::vector<std::byte> heap_objects[sh::heap_count];
    void* heaps[sh::heap_count] = {};
    uint64_t young_next[sh::heap_count] = {};
    uint64_t next_block = 0;
    uint64_t old_next[sh::heap_count] = {};
    uint64_t old_end[sh::heap_count] = {};
    uint64_t entries = 0; // the dictionary's entries array
    uint32_t entry_count = 0;

    std::vector<std::byte> root;
    void* tables = nullptr;
    std::vector<std::byte> groups;
    std::vector<std::byte> threads; // the tables' thread records
    uint64_t save = 0;              // the saved slots the game reads
    uint64_t save_owner = 0;        // the object that holds them

    std::vector<std::string> calls;
    std::vector<std::string> faults;
    int current_heap = 4;
    bool thread_ok = true;
    uint64_t extent = heap_bytes;
    Alloc alloc = Alloc::young;
    bool fault_in_new_array = false;
    bool fault_in_lock = false;
    int lock_depth = 0;              // the current heap's lock, as the thread holds it
    std::vector<uint32_t> at_unlock; // lucia's messages when the lock was given back
    std::vector<uint32_t> saved_at_unlock; // and her saved ones
    std::vector<uint8_t> cards_at_unlock;  // and the card table
    std::function<void()> during_new_array; // what happens in the heap meanwhile
    uint64_t last_array = 0;
    std::vector<std::byte> stray; // an array outside the heap
};

Fake g;

uint64_t young_alloc(std::size_t bytes, int heap)
{
    const uint64_t at = g.young_next[heap];
    g.young_next[heap] += (bytes + 15u) & ~std::size_t{15u};
    return at;
}

// Room in an old block the heap owns; a new block when the last one is full.
uint64_t old_alloc(std::size_t bytes, int heap)
{
    bytes = (bytes + 15u) & ~std::size_t{15u};
    if (g.old_next[heap] == 0u || g.old_next[heap] + bytes > g.old_end[heap]) {
        const uint64_t block = g.next_block;
        g.next_block += sh::block_size;
        put<uint64_t>(block + sh::block_owner, address_of(g.heaps[heap]) + sh::block_owner_bias);
        g.old_next[heap] = block + block_header;
        g.old_end[heap] = block + sh::block_size;
    }
    const uint64_t at = g.old_next[heap];
    g.old_next[heap] += bytes;
    return at;
}

// An object too big for a block: in a region of its own, behind the header
// the game gives such objects. The region starts like no block does.
uint64_t large_alloc(std::size_t bytes, int heap)
{
    bytes = (bytes + 7u) & ~std::size_t{7u};
    const uint64_t region = g.next_block;
    g.next_block += (0x400u + sh::large_header + bytes + 0xFFFFu) & ~uint64_t{0xFFFFu};
    const uint64_t header = region + 0x400u;
    put<uint64_t>(header + sh::large_size, bytes);
    put<uint64_t>(header + sh::large_owner, address_of(g.heaps[heap]) + sh::large_owner_bias);
    put<uint64_t>(header + sh::large_distance, sh::large_header);
    return header + sh::large_header;
}

// The header in front of an object too big for a block.
uint64_t large_header_of(uint64_t object)
{
    return object - sh::large_header;
}

uint64_t make_array(uint64_t at, const FakeClass& element_class, uint64_t element_size,
                    uint32_t length, uint32_t capacity)
{
    put<uint64_t>(at, address_of(&fake_array_type));
    put<uint32_t>(at + sh::array_length, length);
    put<uint32_t>(at + sh::array_capacity, capacity);
    put<uint64_t>(at + sh::array_element_size, element_size);
    put<uint64_t>(at + sh::array_element_class, address_of(&element_class));
    return at;
}

std::size_t array_bytes(uint64_t element_size, uint32_t capacity)
{
    return static_cast<std::size_t>(sh::array_elements + element_size * capacity);
}

uint64_t make_items(const std::vector<uint32_t>& messages, int heap, bool young)
{
    const auto count = static_cast<uint32_t>(messages.size());
    const std::size_t bytes = array_bytes(4u, count);
    const uint64_t items =
        make_array(young ? young_alloc(bytes, heap) : old_alloc(bytes, heap), items_class, 4u,
                   count, count);
    for (uint32_t i = 0; i < count; ++i)
        put<uint32_t>(items + sh::array_elements + 4u * i, messages[i]);
    return items;
}

uint64_t make_list(const std::vector<uint32_t>& messages, int heap, bool young)
{
    const uint64_t items = make_items(messages, heap, young);
    const uint64_t list = young ? young_alloc(0x20u, heap) : old_alloc(0x20u, heap);
    put<uint64_t>(list, address_of(&list_class));
    put<uint64_t>(list + sh::list_items, items);
    put<uint32_t>(list + sh::list_size, static_cast<uint32_t>(messages.size()));
    return list;
}

uint64_t entry_at(uint64_t entries, uint32_t index)
{
    return entries + sh::array_elements + sh::entry_size * index;
}

void set_entry(uint64_t entries, uint32_t index, uint32_t thread, uint64_t list)
{
    const uint64_t entry = entry_at(entries, index);
    put<int32_t>(entry + sh::entry_hash_code, static_cast<int32_t>(thread & 0x7FFFFFFFu));
    put<int32_t>(entry + sh::entry_hash_code + 4u, -1);
    put<uint32_t>(entry + sh::entry_key, thread);
    put<uint64_t>(entry + sh::entry_value, list);
}

uint64_t add_thread(uint32_t thread, const std::vector<uint32_t>& messages, int heap = 2,
                    bool young = false)
{
    const uint64_t list = make_list(messages, heap, young);
    set_entry(g.entries, g.entry_count++, thread, list);
    return list;
}

uint64_t make_dictionary()
{
    return make_array(old_alloc(array_bytes(sh::entry_size, dictionary_capacity), 2),
                      entries_class, sh::entry_size, dictionary_capacity, dictionary_capacity);
}

// The thread's list as the phone would read it: 0 when it has none.
uint64_t list_of(uint32_t thread)
{
    for (uint32_t i = 0; i < dictionary_capacity; ++i) {
        const uint64_t entry = entry_at(g.entries, i);
        if (get<uint32_t>(entry + sh::entry_key) == thread &&
            get<int32_t>(entry + sh::entry_hash_code) >= 0)
            return get<uint64_t>(entry + sh::entry_value);
    }
    return 0u;
}

std::vector<uint32_t> messages_in(uint64_t list)
{
    std::vector<uint32_t> out;
    if (list == 0u)
        return out;
    const uint64_t items = get<uint64_t>(list + sh::list_items);
    const uint32_t size = get<uint32_t>(list + sh::list_size);
    for (uint32_t i = 0; i < size; ++i)
        out.push_back(get<uint32_t>(items + sh::array_elements + 4u * i));
    return out;
}

std::vector<uint32_t> messages_of(uint32_t thread)
{
    return messages_in(list_of(thread));
}

// Puts a message into the fake table: its home group, or the next with room.
void add_message(uint32_t message, uint32_t thread)
{
    const uint64_t data = address_of(g.groups.data());
    for (uint32_t probe = 0; probe < table_groups; ++probe) {
        const uint32_t group = ((message >> 7) + probe) & (table_groups - 1u);
        const uint64_t at = data + uint64_t{group} * tm::group_size;
        for (std::size_t slot = 0; slot < tm::slots_per_group; ++slot) {
            if ((get<uint8_t>(at + slot) & 0x80u) == 0u)
                continue;
            put<uint8_t>(at + slot, static_cast<uint8_t>(message & 0x7Fu));
            const uint64_t record = at + tm::slots_per_group + slot * tm::slot_size;
            put<uint32_t>(record, message);
            put<uint32_t>(record + tm::slot_message, message);
            put<uint32_t>(record + tm::slot_thread, thread);
            return;
        }
    }
}

uint64_t slot_at(uint64_t save, int32_t index)
{
    return save + sh::array_elements + sv::slot_size * static_cast<uint64_t>(index);
}

void set_slot(int32_t index, uint32_t message, uint32_t state = text_message_shown_state)
{
    put<uint32_t>(slot_at(g.save, index) + sv::slot_message, message);
    put<uint32_t>(slot_at(g.save, index) + sv::slot_state, state);
}

uint64_t make_save(int heap = 2, Place place = Place::large, uint32_t slots = save_slots)
{
    const std::size_t bytes = array_bytes(sv::slot_size, slots);
    const uint64_t at = place == Place::large   ? large_alloc(bytes, heap)
                        : place == Place::block ? old_alloc(bytes, heap)
                                                : young_alloc(bytes, heap);
    return make_array(at, save_class, sv::slot_size, slots, slots);
}

uint64_t make_save_owner(uint64_t save, int32_t version = data_version)
{
    const uint64_t owner = old_alloc(sv::owner_bytes, 2);
    put<uint64_t>(owner, address_of(&save_owner_class));
    put<int32_t>(owner + sv::owner_version, version);
    put<uint64_t>(owner + sv::owner_slots, save);
    return owner;
}

// A second save array with the same slots, held by nothing.
uint64_t copy_save(int heap = 2, Place place = Place::large)
{
    const uint64_t copy = make_save(heap, place);
    std::memcpy(at_address(copy + sh::array_elements), at_address(g.save + sh::array_elements),
                sv::slot_size * save_slots);
    return copy;
}

// The save array somewhere else: the same slots, and what holds them pointed
// there. The place it was stays as it is.
uint64_t move_save(int heap = 2, Place place = Place::large)
{
    const uint64_t moved = copy_save(heap, place);
    put<uint64_t>(g.save_owner + sv::owner_slots, moved);
    g.save = moved;
    return moved;
}

// The thread's record in the fake tables; 0 when it has none.
uint64_t thread_record(uint32_t thread)
{
    const uint64_t root = address_of(g.root.data());
    const uint16_t count = get<uint16_t>(root + tm::thread_count);
    for (uint16_t i = 0; i < count; ++i) {
        const uint64_t entry = address_of(g.threads.data()) + uint64_t{i} * tm::thread_entry_size;
        if (get<uint32_t>(entry + tm::thread_key) == thread)
            return entry;
    }
    return 0u;
}

// Gives a thread its run of slots.
void add_thread_record(uint32_t thread, int32_t first, int32_t count)
{
    const uint64_t root = address_of(g.root.data());
    const uint16_t index = get<uint16_t>(root + tm::thread_count);
    const uint64_t entry = address_of(g.threads.data()) + uint64_t{index} * tm::thread_entry_size;
    put<uint32_t>(entry + tm::thread_key, thread);
    put<uint32_t>(entry + tm::thread_hash, thread);
    put<int32_t>(entry + tm::thread_first_slot, first);
    put<int32_t>(entry + tm::thread_slot_count, count);
    put<uint16_t>(root + tm::thread_count, static_cast<uint16_t>(index + 1u));
}

// A run's saved messages: its slots up to the first empty one.
std::vector<uint32_t> saved_in(uint64_t save, int32_t first, int32_t count)
{
    std::vector<uint32_t> out;
    for (int32_t i = 0; i < count; ++i) {
        const uint32_t message = get<uint32_t>(slot_at(save, first + i) + sv::slot_message);
        if (message == 0u)
            break;
        out.push_back(message);
    }
    return out;
}

std::vector<uint32_t> saved_lucia()
{
    return saved_in(g.save, lucia_first, lucia_slots);
}

std::vector<uint32_t> saved_cal()
{
    return saved_in(g.save, cal_first, cal_slots);
}

// How many slots of the save array hold anything.
int slots_filled(uint64_t save)
{
    int n = 0;
    for (uint32_t i = 0; i < get<uint32_t>(save + sh::array_length); ++i)
        n += get<uint64_t>(slot_at(save, static_cast<int32_t>(i))) != 0u ? 1 : 0;
    return n;
}

int cards_marked()
{
    int n = 0;
    for (const uint8_t card : g.cards)
        n += card != 0u ? 1 : 0;
    return n;
}

uint8_t card_of(uint64_t slot)
{
    return g.cards[static_cast<std::size_t>((slot - g.base) >> sh::card_shift)];
}

// The card of `slot` when the heap's lock was last given back: the collector
// may run from then on, so a young array has to be marked by that time.
uint8_t card_at_unlock(uint64_t slot)
{
    const auto index = static_cast<std::size_t>((slot - g.base) >> sh::card_shift);
    return index < g.cards_at_unlock.size() ? g.cards_at_unlock[index] : uint8_t{0};
}

void* fake_enter_heap(void* scope, int32_t heap)
{
    g.calls.push_back("enter:" + std::to_string(heap));
    const int32_t saved[2] = {g.current_heap, -1};
    std::memcpy(scope, saved, sizeof(saved));
    g.current_heap = heap;
    return scope;
}

void fake_leave_heap(void* scope)
{
    int32_t saved[2] = {};
    std::memcpy(saved, scope, sizeof(saved));
    // A heap is never left with its lock still held.
    g.calls.push_back(saved[1] == -1 && g.lock_depth == 0 ? "leave" : "leave?");
    g.current_heap = saved[0];
}

void fake_lock_heap()
{
    g.calls.push_back("lock@" + std::to_string(g.current_heap));
    if (g.fault_in_lock) {
#if defined(_WIN32) && defined(_MSC_VER)
        // Only test_fault_in_lock_gives_heap_back sets this, under the same guard.
        volatile int* null_ptr = nullptr;
        *null_ptr = 1;
#endif
    }
    ++g.lock_depth;
}

void fake_unlock_heap()
{
    g.calls.push_back("unlock@" + std::to_string(g.current_heap));
    g.at_unlock = messages_of(lucia);
    g.saved_at_unlock = saved_lucia();
    g.cards_at_unlock = g.cards;
    --g.lock_depth;
}

void* fake_new_array(uint32_t length, uint32_t capacity, void* element_class)
{
    std::string call = "new_array:" + std::to_string(length) + "@" + std::to_string(g.current_heap);
    if (capacity != 0u || element_class != &items_class)
        call += "?";
    if (g.lock_depth != 1)
        call += "!"; // made without the heap's lock
    g.calls.push_back(call);
    if (g.fault_in_new_array) {
#if defined(_WIN32) && defined(_MSC_VER)
        // Only test_fault_gives_heap_back_and_disables sets this, under the same guard.
        volatile int* null_ptr = nullptr;
        *null_ptr = 1;
#endif
    }
    if (g.during_new_array)
        g.during_new_array();
    const int heap = g.current_heap >= 0 && g.current_heap < 3 ? g.current_heap : 2;
    const std::size_t bytes = array_bytes(4u, length);
    uint64_t at = 0u;
    switch (g.alloc) {
    case Alloc::null:
        return nullptr;
    case Alloc::young:
        at = make_array(young_alloc(bytes, heap), items_class, 4u, length, length);
        break;
    case Alloc::old:
        at = make_array(old_alloc(bytes, heap), items_class, 4u, length, length);
        break;
    case Alloc::wrong_length:
        at = make_array(young_alloc(bytes, heap), items_class, 4u, length - 1u, length - 1u);
        break;
    case Alloc::outside:
        g.stray.assign(bytes + 16u, std::byte{0});
        at = make_array((address_of(g.stray.data()) + 15u) & ~uint64_t{15u}, items_class, 4u,
                        length, length);
        break;
    }
    g.last_array = at;
    return reinterpret_cast<void*>(static_cast<uintptr_t>(at));
}

bool fake_thread_ready() noexcept
{
    return g.thread_ok;
}

std::size_t fake_readable_from(uint64_t address, std::size_t max) noexcept
{
    if (address < g.base || address >= g.base + g.extent)
        return 0u;
    const uint64_t left = g.base + g.extent - address;
    return static_cast<std::size_t>(left < max ? left : max);
}

void fake_on_fault(const char* step, const void*, const FaultReport&) noexcept
{
    g.faults.emplace_back(step);
}

// A heap with lucia's and cal's threads delivered and every message in the
// tables. Nothing young yet.
void reset_fake()
{
    g = Fake{};
    g.heap_store.assign(static_cast<std::size_t>(heap_bytes + sh::block_size), std::byte{0});
    g.base = (address_of(g.heap_store.data()) + sh::block_size - 1u) & ~(sh::block_size - 1u);
    g.heap_base_value = g.base;
    g.young_base_value = g.base;
    g.cards.assign(static_cast<std::size_t>(sh::span >> sh::card_shift), uint8_t{0});
    g.card_table = g.cards.data();
    // Like the game: heap 0 and 1 take 512 KiB of the young part each, heap 2 the rest.
    const uint64_t young_begin[sh::heap_count] = {g.base, g.base + 0x80000u, g.base + 0x100000u};
    const uint64_t young_end[sh::heap_count] = {g.base + 0x80000u, g.base + 0x100000u,
                                                g.base + young_bytes};
    for (std::size_t i = 0; i < sh::heap_count; ++i) {
        g.heap_objects[i].assign(heap_object_bytes, std::byte{0});
        g.heaps[i] = g.heap_objects[i].data();
        const uint64_t heap = address_of(g.heaps[i]);
        put<uint64_t>(heap + sh::heap_young_begin, young_begin[i]);
        put<uint64_t>(heap + sh::heap_young_end, young_end[i]);
        put<uint32_t>(heap + sh::heap_index, static_cast<uint32_t>(i));
        g.young_next[i] = young_begin[i];
    }
    g.next_block = g.base + young_bytes;

    g.entries = make_dictionary();
    add_thread(lucia, {m1, m2, m3});
    add_thread(cal, {c1});

    g.groups.assign(table_groups * tm::group_size, std::byte{0});
    for (uint32_t group = 0; group < table_groups; ++group) {
        for (std::size_t slot = 0; slot < tm::slots_per_group; ++slot)
            put<uint8_t>(address_of(g.groups.data()) + group * tm::group_size + slot, 0x80u);
    }
    g.root.assign(0x100u, std::byte{0});
    put<uint32_t>(address_of(g.root.data()) + tm::groups, table_groups);
    put<uint64_t>(address_of(g.root.data()) + tm::group_data, address_of(g.groups.data()));
    g.tables = g.root.data();
    for (const uint32_t message : {m1, m2, m3, m4, m5})
        add_message(message, lucia);
    add_message(c1, cal);
    add_message(c2, cal);
    add_message(u1, unstarted);

    // The save: each thread's run of slots, and the delivered messages in them.
    const uint64_t root = address_of(g.root.data());
    g.threads.assign(thread_room * tm::thread_entry_size, std::byte{0});
    put<int32_t>(root + tm::version, data_version);
    put<int32_t>(root + tm::save_slots, static_cast<int32_t>(save_slots));
    put<uint64_t>(root + tm::thread_data, address_of(g.threads.data()));
    add_thread_record(lucia, lucia_first, lucia_slots);
    add_thread_record(cal, cal_first, cal_slots);
    add_thread_record(unstarted, unstarted_first, unstarted_slots);
    g.save = make_save();
    g.save_owner = make_save_owner(g.save);
    set_slot(lucia_first, m1);
    set_slot(lucia_first + 1, m2);
    set_slot(lucia_first + 2, m3);
    set_slot(cal_first, c1);
}

void make_native(TextMessagesNative& native)
{
    native.game.tables = &g.tables;
    native.game.array_type = &fake_array_type;
    native.game.heap_base = &g.heap_base_value;
    native.game.young_base = &g.young_base_value;
    native.game.card_table = &g.card_table;
    native.game.heaps = g.heaps;
    native.game.enter_heap = fake_enter_heap;
    native.game.leave_heap = fake_leave_heap;
    native.game.new_array = fake_new_array;
    native.game.lock_heap = fake_lock_heap;
    native.game.unlock_heap = fake_unlock_heap;
    native.thread_ready = fake_thread_ready;
    native.readable_from = fake_readable_from;
    native.on_fault = fake_on_fault;
}

// The status, and the bool the native returned (-1: none).
struct Result {
    vise_status_t status = VISE_OK;
    int value = -1;
};

Result add(TextMessagesNative& native, uint32_t message)
{
    NativeCallContext ctx;
    ctx.push_u64(message);
    Result result{text_message_add_native(&native, ctx)};
    if (ctx.return_count > 0u)
        result.value = static_cast<int>(ctx.returns[0]);
    return result;
}

bool added(const Result& result)
{
    return result.status == VISE_OK && result.value == 1;
}

bool refused(const Result& result)
{
    return result.status == VISE_OK && result.value == 0;
}

using Messages = std::vector<uint32_t>;
using Calls = std::vector<std::string>;

// Nothing in the heap changed and the game was not called.
bool untouched()
{
    return g.calls.empty() && cards_marked() == 0 && messages_of(lucia) == Messages{m1, m2, m3} &&
           messages_of(cal) == Messages{c1} && saved_lucia() == Messages{m1, m2, m3} &&
           saved_cal() == Messages{c1} && slots_filled(g.save) == 4 && g.current_heap == 4 &&
           g.lock_depth == 0;
}

bool test_add_appends_in_a_new_array()
{
    reset_fake();
    TextMessagesNative native;
    make_native(native);
    const uint64_t list = list_of(lucia);
    const uint64_t old_items = get<uint64_t>(list + sh::list_items);

    CHECK(added(add(native, m4)));
    CHECK(messages_of(lucia) == Messages{m1, m2, m3, m4});
    CHECK(messages_of(cal) == Messages{c1});
    CHECK(list_of(lucia) == list);

    // A new array of exactly four, made by the game in the list's heap with
    // that heap's lock held; the list changed before the lock was given back,
    // and the heap that was current before is current again.
    CHECK(g.calls == Calls{"enter:2", "lock@2", "new_array:4@2", "unlock@2", "leave"});
    CHECK(g.at_unlock == Messages{m1, m2, m3, m4});
    CHECK(g.lock_depth == 0);
    CHECK(g.current_heap == 4);
    const uint64_t items = get<uint64_t>(list + sh::list_items);
    CHECK(items == g.last_array);
    CHECK(items != old_items);
    CHECK(get<uint32_t>(items + sh::array_length) == 4u);
    CHECK(get<uint32_t>(items + sh::array_capacity) == 4u);
    CHECK(get<uint32_t>(list + sh::list_size) == 4u);

    // The message's saved slot is filled too, the next one of the thread's
    // run, with the state of a message that was read, before the lock was
    // given back. No other slot changed.
    CHECK(saved_lucia() == Messages{m1, m2, m3, m4});
    CHECK(get<uint32_t>(slot_at(g.save, lucia_first + 3) + sv::slot_state) ==
          text_message_shown_state);
    CHECK(g.saved_at_unlock == Messages{m1, m2, m3, m4});
    CHECK(saved_cal() == Messages{c1});
    CHECK(slots_filled(g.save) == 5);

    // The old array is left as it was, for the collector.
    CHECK(get<uint32_t>(old_items + sh::array_length) == 3u);
    CHECK(get<uint32_t>(old_items + sh::array_elements + 8u) == m3);

    // The list is old and the array young: the card of the list's items field
    // is marked, and no other, before the lock was given back.
    CHECK(card_of(list + sh::list_items) == 1u);
    CHECK(card_at_unlock(list + sh::list_items) == 1u);
    CHECK(cards_marked() == 1);
    CHECK(g.faults.empty());
    return true;
}

bool test_add_twice_grows_twice()
{
    reset_fake();
    TextMessagesNative native;
    make_native(native);
    CHECK(added(add(native, m4)));
    CHECK(added(add(native, m5)));
    CHECK(added(add(native, c2)));
    CHECK(messages_of(lucia) == Messages{m1, m2, m3, m4, m5});
    CHECK(messages_of(cal) == Messages{c1, c2});
    CHECK(saved_lucia() == Messages{m1, m2, m3, m4, m5});
    CHECK(saved_cal() == Messages{c1, c2});
    CHECK(slots_filled(g.save) == 7);
    CHECK(g.calls == Calls{"enter:2", "lock@2", "new_array:4@2", "unlock@2", "leave",
                           "enter:2", "lock@2", "new_array:5@2", "unlock@2", "leave",
                           "enter:2", "lock@2", "new_array:2@2", "unlock@2", "leave"});
    return true;
}

bool test_message_past_a_full_group_is_found()
{
    reset_fake();
    TextMessagesNative native;
    make_native(native);
    // Sixteen more messages with m4's home group fill it; the next one of
    // that group sits in the group after it.
    const uint32_t home = (m4 >> 7) & (table_groups - 1u);
    uint32_t late = 0u;
    for (uint32_t i = 1; late == 0u; ++i) {
        const uint32_t message = 0x40000000u + (i << 7);
        if (((message >> 7) & (table_groups - 1u)) != home)
            continue;
        const uint64_t group = address_of(g.groups.data()) + uint64_t{home} * tm::group_size;
        bool full = true;
        for (std::size_t slot = 0; slot < tm::slots_per_group; ++slot)
            full = full && (get<uint8_t>(group + slot) & 0x80u) == 0u;
        add_message(message, lucia);
        if (full)
            late = message;
    }
    CHECK(added(add(native, late)));
    CHECK(messages_of(lucia) == Messages{m1, m2, m3, late});
    return true;
}

bool test_unknown_message_refused()
{
    reset_fake();
    TextMessagesNative native;
    make_native(native);
    CHECK(refused(add(native, 0xDEADBEEFu)));
    CHECK(refused(add(native, 0u)));
    CHECK(untouched());
    return true;
}

bool test_thread_without_a_list_refused()
{
    reset_fake();
    TextMessagesNative native;
    make_native(native);
    CHECK(refused(add(native, u1)));
    CHECK(untouched());
    CHECK(list_of(unstarted) == 0u);
    return true;
}

bool test_message_already_shown_refused()
{
    reset_fake();
    TextMessagesNative native;
    make_native(native);
    CHECK(refused(add(native, m2)));
    CHECK(untouched());
    CHECK(added(add(native, m4)));
    g.calls.clear();
    CHECK(refused(add(native, m4)));
    CHECK(g.calls.empty());
    CHECK(messages_of(lucia) == Messages{m1, m2, m3, m4});
    return true;
}

bool test_no_tables_refused()
{
    reset_fake();
    TextMessagesNative native;
    make_native(native);
    g.tables = nullptr;
    CHECK(refused(add(native, m4)));
    CHECK(untouched());
    return true;
}

bool test_no_dictionary_refused()
{
    reset_fake();
    TextMessagesNative native;
    make_native(native);
    // Not the phone's dictionary any more: another element class.
    put<uint64_t>(g.entries + sh::array_element_class, address_of(&other_class));
    CHECK(refused(add(native, m4)));
    CHECK(g.calls.empty() && cards_marked() == 0 && g.current_heap == 4);
    return true;
}

bool test_two_dictionaries_refused()
{
    reset_fake();
    TextMessagesNative native;
    make_native(native);
    // A second dictionary of lists, as a save loaded again leaves behind
    // until the collector has run: which one the phone reads is not known.
    const uint64_t second = make_dictionary();
    set_entry(second, 0u, lucia, make_list({m1}, 2, false));
    CHECK(refused(add(native, m4)));
    CHECK(untouched());
    return true;
}

bool test_heap_not_as_expected_refused()
{
    const auto refuses = [](const std::function<void()>& damage) {
        reset_fake();
        TextMessagesNative native;
        make_native(native);
        damage();
        const Result result = add(native, m4);
        return refused(result) && g.calls.empty() && cards_marked() == 0 && g.faults.empty() &&
               !native.disabled.load();
    };
    const auto list = [] { return list_of(lucia); };
    const auto items = [&] { return get<uint64_t>(list() + sh::list_items); };

    // The list is not a list.
    CHECK(refuses([&] { put<uint64_t>(list(), address_of(&other_class)); }));
#if (defined(_WIN32) && defined(_MSC_VER)) || defined(__linux__)
    // Its class pointer leads nowhere: not a list, and no reason to turn off.
    CHECK(refuses([&] { put<uint64_t>(list(), uint64_t{8}); }));
#endif
    // Its items are not an array, hold something else, or the wrong size of thing.
    CHECK(refuses([&] { put<uint64_t>(items(), uint64_t{0}); }));
    CHECK(refuses(
        [&] { put<uint64_t>(items() + sh::array_element_class, address_of(&other_class)); }));
    CHECK(refuses([&] { put<uint64_t>(items() + sh::array_element_size, uint64_t{8}); }));
    // More messages than the array holds, or an array with more room than it says.
    CHECK(refuses([&] { put<uint32_t>(list() + sh::list_size, 4u); }));
    CHECK(refuses([&] { put<uint32_t>(items() + sh::array_length, 9u); }));
    // Longer than any thread, or running out of the heap.
    CHECK(refuses([&] {
        put<uint32_t>(items() + sh::array_length, text_message_max_list + 1u);
        put<uint32_t>(items() + sh::array_capacity, text_message_max_list + 1u);
    }));
    // The list or its items are not in the heap.
    CHECK(refuses([&] {
        const uint64_t entry = entry_at(g.entries, 0u);
        put<uint64_t>(entry + sh::entry_value, address_of(&list_class));
    }));
    CHECK(refuses([&] { put<uint64_t>(list() + sh::list_items, address_of(&list_class)); }));
    // No heap owns the list's block, or the owner is not the heap it says it is.
    CHECK(refuses([&] {
        const uint64_t block = list() & ~(sh::block_size - 1u);
        put<uint64_t>(block + sh::block_owner, address_of(&other_class) + sh::block_owner_bias);
    }));
    CHECK(refuses([] { put<uint32_t>(address_of(g.heaps[2]) + sh::heap_index, 1u); }));
    // Two entries for the thread.
    CHECK(refuses([] { set_entry(g.entries, g.entry_count++, lucia, list_of(cal)); }));
    // No heap, or a heap that is not there to read.
    CHECK(refuses([] { g.heap_base_value = 0u; }));
    CHECK(refuses([] { g.extent = 0u; }));
    return true;
}

bool test_only_readable_heap_is_searched()
{
    reset_fake();
    TextMessagesNative native;
    make_native(native);
    // Readable only as far as the young part: the dictionary lies past it.
    g.extent = young_bytes;
    CHECK(refused(add(native, m4)));
    CHECK(untouched());
    g.extent = heap_bytes;
    CHECK(added(add(native, m4)));
    return true;
}

bool test_list_in_another_heap()
{
    reset_fake();
    TextMessagesNative native;
    make_native(native);
    // An old list that heap 1 owns, and a young one in heap 0. The saved slots
    // are in the list's heap each time (it is that heap's lock that is held):
    // too big for a block, then young.
    constexpr uint32_t in_one = 0x0000AAA1u;
    constexpr uint32_t in_zero = 0x0000AAA0u;
    constexpr uint32_t one_next = 0x50000001u;
    constexpr uint32_t zero_next = 0x50000002u;
    add_thread(in_one, {c1}, 1, false);
    const uint64_t young_list = add_thread(in_zero, {c1}, 0, true);
    add_thread_record(in_one, 20, 2);
    add_thread_record(in_zero, 22, 2);
    set_slot(20, c1);
    set_slot(22, c1);
    add_message(one_next, in_one);
    add_message(zero_next, in_zero);

    move_save(1);
    CHECK(added(add(native, one_next)));
    move_save(0, Place::young);
    CHECK(added(add(native, zero_next)));
    CHECK(g.calls == Calls{"enter:1", "lock@1", "new_array:2@1", "unlock@1", "leave",
                           "enter:0", "lock@0", "new_array:2@0", "unlock@0", "leave"});
    CHECK(messages_of(in_one) == Messages{c1, one_next});
    CHECK(messages_of(in_zero) == Messages{c1, zero_next});
    CHECK(saved_in(g.save, 20, 2) == Messages{c1, one_next});
    CHECK(saved_in(g.save, 22, 2) == Messages{c1, zero_next});
    // Only the lists' fields are marked: a saved slot holds no object.
    CHECK(cards_marked() == 2);
    // A young list still gets its card: the barrier does not ask how old the
    // object written to is.
    CHECK(card_of(young_list + sh::list_items) == 1u);
    CHECK(card_at_unlock(young_list + sh::list_items) == 1u);
    return true;
}

bool test_old_array_marks_no_card()
{
    reset_fake();
    TextMessagesNative native;
    make_native(native);
    g.alloc = Alloc::old;
    CHECK(added(add(native, m4)));
    CHECK(messages_of(lucia) == Messages{m1, m2, m3, m4});
    CHECK(cards_marked() == 0);
    return true;
}

bool test_list_that_moved_is_found_again()
{
    reset_fake();
    TextMessagesNative native;
    make_native(native);
    const uint64_t stale = list_of(lucia);
    const uint64_t stale_items = get<uint64_t>(stale + sh::list_items);
    uint64_t moved = 0u;
    // Making the array runs a collection that moves the list.
    g.during_new_array = [&] {
        moved = make_list({m1, m2, m3}, 2, false);
        set_entry(g.entries, 0u, lucia, moved);
    };
    CHECK(added(add(native, m4)));
    CHECK(moved != 0u && list_of(lucia) == moved);
    CHECK(messages_in(moved) == Messages{m1, m2, m3, m4});
    CHECK(get<uint64_t>(moved + sh::list_items) == g.last_array);
    // The place the list used to be was not written to.
    CHECK(get<uint64_t>(stale + sh::list_items) == stale_items);
    CHECK(get<uint32_t>(stale + sh::list_size) == 3u);
    CHECK(card_of(moved + sh::list_items) == 1u);
    CHECK(card_at_unlock(moved + sh::list_items) == 1u);
    CHECK(cards_marked() == 1);
    return true;
}

bool test_list_that_changed_meanwhile_is_left()
{
    const auto left_alone = [](const std::function<void()>& meanwhile, const Messages& after) {
        reset_fake();
        TextMessagesNative native;
        make_native(native);
        // Lucia's next saved slot, message and state, where it was and where
        // it is once the heap changed: neither is written to.
        const uint64_t slot_before = slot_at(g.save, lucia_first + 3);
        const uint64_t kept_before = get<uint64_t>(slot_before);
        uint64_t slot_after = 0u;
        uint64_t kept_after = 0u;
        g.during_new_array = [&] {
            meanwhile();
            slot_after = slot_at(g.save, lucia_first + 3);
            kept_after = get<uint64_t>(slot_after);
        };
        const Result result = add(native, m4);
        return refused(result) &&
               g.calls == Calls{"enter:2", "lock@2", "new_array:4@2", "unlock@2", "leave"} &&
               g.current_heap == 4 && g.lock_depth == 0 && cards_marked() == 0 &&
               messages_of(lucia) == after && !native.disabled.load() && slot_after != 0u &&
               get<uint64_t>(slot_after) == kept_after &&
               (slot_after == slot_before || get<uint64_t>(slot_before) == kept_before);
    };
    // The thread is gone.
    CHECK(left_alone([] { put<int32_t>(entry_at(g.entries, 0u) + sh::entry_hash_code, -1); }, {}));
    // It got shorter, longer, or the message some other way.
    CHECK(left_alone([] { set_entry(g.entries, 0u, lucia, make_list({m1, m2}, 2, false)); },
                     {m1, m2}));
    CHECK(left_alone([] { set_entry(g.entries, 0u, lucia, make_list({m1, m2, m3, m5}, 2, false)); },
                     {m1, m2, m3, m5}));
    CHECK(left_alone([] { set_entry(g.entries, 0u, lucia, make_list({m1, m2, m4}, 2, false)); },
                     {m1, m2, m4}));
    // It is in another heap now: the array was made for this one.
    CHECK(left_alone([] { set_entry(g.entries, 0u, lucia, make_list({m1, m2, m3}, 1, false)); },
                     {m1, m2, m3}));
    // Its next saved slot was taken, the saved slots are gone, or they are in
    // another heap now.
    CHECK(left_alone([] { set_slot(lucia_first + 3, m5); }, {m1, m2, m3}));
    CHECK(left_alone([] { put<uint64_t>(g.save_owner, address_of(&other_class)); }, {m1, m2, m3}));
    CHECK(left_alone([] { move_save(1); }, {m1, m2, m3}));
    return true;
}

bool test_thread_with_no_free_slot_refused()
{
    reset_fake();
    TextMessagesNative native;
    make_native(native);
    // cal's run is two slots: one more message fits, the one after it does not.
    constexpr uint32_t c3 = 0x20000003u;
    add_message(c3, cal);
    CHECK(added(add(native, c2)));
    g.calls.clear();
    CHECK(refused(add(native, c3)));
    CHECK(g.calls.empty());
    CHECK(messages_of(cal) == Messages{c1, c2});
    CHECK(saved_cal() == Messages{c1, c2});
    CHECK(slots_filled(g.save) == 5);
    CHECK(!native.disabled.load());
    return true;
}

bool test_saved_slots_not_as_expected_refused()
{
    // The list is left as it is and the game is not called. `slots` is how
    // many slots hold something afterwards: what the damage left, no more.
    const auto refuses = [](const std::function<void()>& damage, int slots) {
        reset_fake();
        TextMessagesNative native;
        make_native(native);
        damage();
        const Result result = add(native, m4);
        return refused(result) && g.calls.empty() && cards_marked() == 0 && g.faults.empty() &&
               !native.disabled.load() && messages_of(lucia) == Messages{m1, m2, m3} &&
               slots_filled(g.save) == slots &&
               get<uint32_t>(slot_at(g.save, lucia_first + 3) + sv::slot_message) != m4;
    };
    const auto root = [] { return address_of(g.root.data()); };

    // The thread's next slot holds a message already, or only a state.
    CHECK(refuses([] { set_slot(lucia_first + 3, m5); }, 5));
    CHECK(refuses([] { set_slot(lucia_first + 3, 0u, 1u); }, 5));
    // A later slot of its run is not empty.
    CHECK(refuses([] { set_slot(lucia_first + 5, m5); }, 5));
    // The saved messages are not the list's: another message, one fewer.
    CHECK(refuses([] { set_slot(lucia_first + 1, m5); }, 4));
    CHECK(refuses([] { set_slot(lucia_first + 2, 0u, 0u); }, 3));
    // The tables have no record of the thread, two of them, or one that is
    // not its own.
    CHECK(refuses([&] { put<uint16_t>(root() + tm::thread_count, uint16_t{0}); }, 4));
    CHECK(refuses([] { add_thread_record(lucia, 24, 4); }, 4));
    CHECK(refuses([] { put<uint32_t>(thread_record(lucia) + tm::thread_hash, cal); }, 4));
    // Its run of slots is empty, starts before the save or ends past it.
    CHECK(refuses([] { put<int32_t>(thread_record(lucia) + tm::thread_slot_count, 0); }, 4));
    CHECK(refuses([] { put<int32_t>(thread_record(lucia) + tm::thread_first_slot, -1); }, 4));
    CHECK(refuses(
        [] {
            put<int32_t>(thread_record(lucia) + tm::thread_first_slot,
                         static_cast<int32_t>(save_slots) - 2);
        },
        4));
    // The tables say the save has another number of slots than the array has.
    CHECK(refuses([&] { put<int32_t>(root() + tm::save_slots, 31); }, 4));
    CHECK(refuses([&] { put<int32_t>(root() + tm::save_slots, 0); }, 4));
    // Nothing holds the save array, what holds it is of another data version,
    // or it is not an array of saved slots.
    CHECK(refuses([] { put<uint64_t>(g.save_owner, address_of(&other_class)); }, 4));
    CHECK(refuses([] { put<int32_t>(g.save_owner + sv::owner_version, data_version + 1); }, 4));
    CHECK(refuses(
        [] { put<uint64_t>(g.save + sh::array_element_class, address_of(&other_class)); }, 4));
    CHECK(refuses([] { put<uint64_t>(g.save + sh::array_element_size, uint64_t{4}); }, 4));
    CHECK(refuses([] { put<uint64_t>(g.save_owner + sv::owner_slots, address_of(&list_class)); },
                  4));
    // Two save arrays that something holds: which one the game reads is not known.
    CHECK(refuses([] { make_save_owner(copy_save()); }, 4));
    // The saved slots are in another heap than the list: the lock of the
    // list's heap does not hold them still.
    CHECK(refuses([] { move_save(1); }, 4));
    CHECK(refuses([] { move_save(1, Place::block); }, 4));
    CHECK(refuses([] { move_save(0, Place::young); }, 4));
    // The header in front of the save array is not the one the game gives an
    // object too big for a block: another size, no heap's large-object space,
    // or a distance that does not lead back to it.
    const auto header = [] { return large_header_of(g.save); };
    CHECK(refuses([&] { put<uint64_t>(header() + sh::large_size, uint64_t{0x100}); }, 4));
    CHECK(refuses(
        [&] {
            put<uint64_t>(header() + sh::large_owner,
                          address_of(g.heaps[2]) + sh::block_owner_bias);
        },
        4));
    CHECK(refuses([&] { put<uint64_t>(header() + sh::large_owner, uint64_t{0}); }, 4));
    CHECK(refuses([&] { put<uint64_t>(header() + sh::large_distance, uint64_t{0x30}); }, 4));
    CHECK(refuses([&] { put<uint64_t>(header() + sh::large_distance, uint64_t{0}); }, 4));
    return true;
}

bool test_saved_slots_in_a_block_or_young()
{
    // The game's save array is too big for a block; one that is not has its
    // heap in the block's header, or is in a heap's young part.
    for (const Place place : {Place::block, Place::young}) {
        reset_fake();
        TextMessagesNative native;
        make_native(native);
        const uint64_t stale = g.save;
        move_save(2, place);
        CHECK(added(add(native, m4)));
        CHECK(saved_lucia() == Messages{m1, m2, m3, m4});
        CHECK(messages_of(lucia) == Messages{m1, m2, m3, m4});
        CHECK(slots_filled(stale) == 4);
        // A slot holds no object: only the list's field has its card.
        CHECK(cards_marked() == 1);
    }
    return true;
}

bool test_large_object_flags_are_not_its_size()
{
    reset_fake();
    TextMessagesNative native;
    make_native(native);
    // The low bits of the size in the header are flags.
    const uint64_t header = large_header_of(g.save);
    put<uint64_t>(header + sh::large_size, get<uint64_t>(header + sh::large_size) | 2u);
    CHECK(added(add(native, m4)));
    CHECK(saved_lucia() == Messages{m1, m2, m3, m4});
    return true;
}

// A holder of saved slots in the last bytes of the readable heap is seen like
// any other: with the one the game reads that makes two, and which one the
// game reads is not known.
bool test_holder_at_the_end_of_the_heap_counts()
{
    const auto add_with_holder_at_end = [](uint64_t readable) {
        reset_fake();
        TextMessagesNative native;
        make_native(native);
        const uint64_t copy = copy_save();
        const uint64_t holder = g.next_block;
        put<uint64_t>(holder, address_of(&save_owner_class));
        put<int32_t>(holder + sv::owner_version, data_version);
        put<uint64_t>(holder + sv::owner_slots, copy);
        g.extent = holder + readable - g.base;
        return add(native, m4);
    };
    // The holder ends where the readable heap ends, or 8 bytes before.
    CHECK(refused(add_with_holder_at_end(sv::owner_bytes)));
    CHECK(g.calls.empty() && messages_of(lucia) == Messages{m1, m2, m3} &&
          slots_filled(g.save) == 4);
    CHECK(refused(add_with_holder_at_end(sv::owner_bytes + 8u)));
    CHECK(g.calls.empty());
    // Its slots field is past the end: it is not read, and the one holder
    // left is used.
    CHECK(added(add_with_holder_at_end(sv::owner_bytes - 8u)));
    CHECK(messages_of(lucia) == Messages{m1, m2, m3, m4});
    return true;
}

bool test_save_array_nothing_holds_is_ignored()
{
    reset_fake();
    TextMessagesNative native;
    make_native(native);
    // What a save loaded again leaves behind until the collector has run:
    // the same slots, held by nothing.
    const uint64_t stale = copy_save();
    CHECK(added(add(native, m4)));
    CHECK(saved_lucia() == Messages{m1, m2, m3, m4});
    CHECK(saved_in(stale, lucia_first, lucia_slots) == Messages{m1, m2, m3});
    CHECK(slots_filled(stale) == 4);
    return true;
}

bool test_saved_slots_that_moved_are_found_again()
{
    reset_fake();
    TextMessagesNative native;
    make_native(native);
    // A young save array, which making the new array's collection moves into
    // a block.
    const uint64_t stale = move_save(2, Place::young);
    uint64_t moved = 0u;
    g.during_new_array = [&] { moved = move_save(2, Place::block); };
    CHECK(added(add(native, m4)));
    CHECK(moved != 0u && moved != stale);
    CHECK(saved_in(moved, lucia_first, lucia_slots) == Messages{m1, m2, m3, m4});
    // The place the slots used to be was not written to.
    CHECK(saved_in(stale, lucia_first, lucia_slots) == Messages{m1, m2, m3});
    CHECK(slots_filled(stale) == 4);
    return true;
}

bool test_no_array_refused()
{
    reset_fake();
    TextMessagesNative native;
    make_native(native);
    g.alloc = Alloc::null;
    CHECK(refused(add(native, m4)));
    CHECK(g.calls == Calls{"enter:2", "lock@2", "new_array:4@2", "unlock@2", "leave"});
    CHECK(g.current_heap == 4 && g.lock_depth == 0);
    CHECK(messages_of(lucia) == Messages{m1, m2, m3});
    CHECK(cards_marked() == 0);
    CHECK(!native.disabled.load());
    return true;
}

bool test_unexpected_array_turns_the_native_off()
{
    for (const Alloc alloc : {Alloc::wrong_length, Alloc::outside}) {
        reset_fake();
        TextMessagesNative native;
        make_native(native);
        g.alloc = alloc;
        CHECK(add(native, m4).status == VISE_ERR_INTERNAL);
        CHECK(g.calls == Calls{"enter:2", "lock@2", "new_array:4@2", "unlock@2", "leave"});
        CHECK(g.current_heap == 4 && g.lock_depth == 0);
        CHECK(messages_of(lucia) == Messages{m1, m2, m3});
        CHECK(cards_marked() == 0);
        CHECK(native.disabled.load());
        g.calls.clear();
        g.alloc = Alloc::young;
        CHECK(add(native, m4).status == VISE_ERR_UNAVAILABLE);
        CHECK(g.calls.empty());
    }
    return true;
}

bool test_argument_and_thread_checks()
{
    reset_fake();
    TextMessagesNative native;
    make_native(native);

    NativeCallContext none;
    CHECK(text_message_add_native(&native, none) == VISE_ERR_INVALID_ARG);
    NativeCallContext two;
    two.push_u64(m4);
    two.push_u64(lucia);
    CHECK(text_message_add_native(&native, two) == VISE_ERR_INVALID_ARG);
    // A hash wider than 32 bits (a call with a 64-bit argument) is not cut
    // down to the message in its low half.
    NativeCallContext wide;
    wide.push_u64((uint64_t{1} << 32) | m4);
    CHECK(text_message_add_native(&native, wide) == VISE_ERR_INVALID_ARG);
    CHECK(untouched());

    g.thread_ok = false;
    CHECK(add(native, m4).status == VISE_ERR_UNAVAILABLE);
    g.thread_ok = true;
    CHECK(untouched());

    CHECK(text_message_add_native(nullptr, none) == VISE_ERR_INTERNAL);
    const auto incomplete = [](const std::function<void(TextMessagesNative&)>& drop) {
        TextMessagesNative partial;
        make_native(partial);
        drop(partial);
        return add(partial, m4).status == VISE_ERR_INTERNAL && g.calls.empty();
    };
    CHECK(incomplete([](TextMessagesNative& n) { n.game.tables = nullptr; }));
    CHECK(incomplete([](TextMessagesNative& n) { n.game.array_type = nullptr; }));
    CHECK(incomplete([](TextMessagesNative& n) { n.game.heap_base = nullptr; }));
    CHECK(incomplete([](TextMessagesNative& n) { n.game.young_base = nullptr; }));
    CHECK(incomplete([](TextMessagesNative& n) { n.game.card_table = nullptr; }));
    CHECK(incomplete([](TextMessagesNative& n) { n.game.heaps = nullptr; }));
    CHECK(incomplete([](TextMessagesNative& n) { n.game.enter_heap = nullptr; }));
    CHECK(incomplete([](TextMessagesNative& n) { n.game.leave_heap = nullptr; }));
    CHECK(incomplete([](TextMessagesNative& n) { n.game.new_array = nullptr; }));
    CHECK(incomplete([](TextMessagesNative& n) { n.game.lock_heap = nullptr; }));
    CHECK(incomplete([](TextMessagesNative& n) { n.game.unlock_heap = nullptr; }));
    CHECK(incomplete([](TextMessagesNative& n) { n.thread_ready = nullptr; }));
    CHECK(incomplete([](TextMessagesNative& n) { n.readable_from = nullptr; }));
    CHECK(untouched());
    return true;
}

#if defined(_WIN32) && defined(_MSC_VER)
bool test_fault_gives_heap_back_and_disables()
{
    reset_fake();
    TextMessagesNative native;
    make_native(native);
    g.fault_in_new_array = true;
    CHECK(add(native, m4).status == VISE_ERR_INTERNAL);
    // The lock is given back and the heap that was current is current again
    // whatever the game did.
    CHECK(g.calls == Calls{"enter:2", "lock@2", "new_array:4@2", "unlock@2", "leave"});
    CHECK(g.current_heap == 4 && g.lock_depth == 0);
    CHECK(g.faults == Calls{"new_array"});
    CHECK(native.disabled.load());
    CHECK(messages_of(lucia) == Messages{m1, m2, m3});
    CHECK(cards_marked() == 0);

    g.fault_in_new_array = false;
    g.calls.clear();
    CHECK(add(native, m4).status == VISE_ERR_UNAVAILABLE);
    CHECK(g.calls.empty());
    return true;
}

bool test_fault_in_lock_gives_heap_back()
{
    reset_fake();
    TextMessagesNative native;
    make_native(native);
    g.fault_in_lock = true;
    CHECK(add(native, m4).status == VISE_ERR_INTERNAL);
    // A lock that was never taken is not given back; the heap is.
    CHECK(g.calls == Calls{"enter:2", "lock@2", "leave"});
    CHECK(g.current_heap == 4 && g.lock_depth == 0);
    CHECK(g.faults == Calls{"lock_heap"});
    CHECK(native.disabled.load());
    CHECK(messages_of(lucia) == Messages{m1, m2, m3});
    CHECK(cards_marked() == 0);
    return true;
}

bool test_fault_while_searching_disables()
{
    reset_fake();
    TextMessagesNative native;
    make_native(native);
    // The tables point at nothing readable.
    put<uint64_t>(address_of(g.root.data()) + tm::group_data, uint64_t{16});
    CHECK(add(native, m4).status == VISE_ERR_INTERNAL);
    CHECK(g.faults == Calls{"tables"});
    CHECK(native.disabled.load());
    CHECK(g.calls.empty());
    CHECK(messages_of(lucia) == Messages{m1, m2, m3});
    return true;
}
#endif

bool test_addresses_from_profile()
{
    TextMessagesHook hook{};
    hook.tables = 0x100u;
    hook.array_type = 0x200u;
    hook.heap_base = 0x300u;
    hook.young_base = 0x400u;
    hook.card_table = 0x500u;
    hook.heaps = 0x600u;
    hook.enter_heap = 0x700u;
    hook.leave_heap = 0x800u;
    hook.new_array = 0x900u;
    hook.lock_heap = 0xA00u;
    hook.unlock_heap = 0xB00u;
    constexpr uint64_t image = 0x7FF600000000ull;
    TextMessagesGame game{};
    CHECK(resolve_text_messages(hook, image, 0x1000u, game));
    CHECK(address_of(game.tables) == image + 0x100u);
    CHECK(address_of(game.array_type) == image + 0x200u);
    CHECK(address_of(game.heap_base) == image + 0x300u);
    CHECK(address_of(game.young_base) == image + 0x400u);
    CHECK(address_of(game.card_table) == image + 0x500u);
    CHECK(address_of(game.heaps) == image + 0x600u);
    CHECK(address_of(reinterpret_cast<const void*>(game.enter_heap)) == image + 0x700u);
    CHECK(address_of(reinterpret_cast<const void*>(game.leave_heap)) == image + 0x800u);
    CHECK(address_of(reinterpret_cast<const void*>(game.new_array)) == image + 0x900u);
    CHECK(address_of(reinterpret_cast<const void*>(game.lock_heap)) == image + 0xA00u);
    CHECK(address_of(reinterpret_cast<const void*>(game.unlock_heap)) == image + 0xB00u);

    // Every address is needed and must lie inside the image.
    TextMessagesGame unused{};
    CHECK(!resolve_text_messages(hook, 0u, 0x1000u, unused));
    CHECK(!resolve_text_messages(hook, image, 0u, unused));
    CHECK(!resolve_text_messages(hook, image, 0xB00u, unused));
    for (uint32_t TextMessagesHook::* const field :
         {&TextMessagesHook::tables, &TextMessagesHook::array_type, &TextMessagesHook::heap_base,
          &TextMessagesHook::young_base, &TextMessagesHook::card_table, &TextMessagesHook::heaps,
          &TextMessagesHook::enter_heap, &TextMessagesHook::leave_heap,
          &TextMessagesHook::new_array, &TextMessagesHook::lock_heap,
          &TextMessagesHook::unlock_heap}) {
        TextMessagesHook missing = hook;
        missing.*field = 0u;
        CHECK(!resolve_text_messages(missing, image, 0x1000u, unused));
    }
    CHECK(unused.tables == nullptr && unused.new_array == nullptr && unused.unlock_heap == nullptr);
    return true;
}

bool test_addresses_from_located_code()
{
    static constexpr const char* names[] = {"tables",     "array_type", "heap_base",  "young_base",
                                            "card_table", "heaps",      "enter_heap", "leave_heap",
                                            "new_array",  "lock_heap",  "unlock_heap"};
    LocatorResult located{};
    located.ok = true;
    uint32_t rva = 0x1000u;
    for (const char* name : names)
        located.found.push_back(LocatedAddress{name, rva += 0x10u});
    located.found.push_back(LocatedAddress{"anchor", 0x9999u});

    TextMessagesHook hook{};
    CHECK(text_messages_from_located(located, hook));
    CHECK(hook.tables == 0x1010u);
    CHECK(hook.array_type == 0x1020u);
    CHECK(hook.heap_base == 0x1030u);
    CHECK(hook.young_base == 0x1040u);
    CHECK(hook.card_table == 0x1050u);
    CHECK(hook.heaps == 0x1060u);
    CHECK(hook.enter_heap == 0x1070u);
    CHECK(hook.leave_heap == 0x1080u);
    CHECK(hook.new_array == 0x1090u);
    CHECK(hook.lock_heap == 0x10A0u);
    CHECK(hook.unlock_heap == 0x10B0u);

    for (std::size_t drop = 0; drop < std::size(names); ++drop) {
        LocatorResult partial = located;
        partial.found.erase(partial.found.begin() + static_cast<std::ptrdiff_t>(drop));
        TextMessagesHook unused{};
        CHECK(!text_messages_from_located(partial, unused));
    }
    LocatorResult failed = located;
    failed.ok = false;
    TextMessagesHook unused{};
    CHECK(!text_messages_from_located(failed, unused));
    return true;
}

} // namespace

int main()
{
    struct Test {
        const char* name;
        bool (*run)();
    };
    const Test tests[] = {
        {"add_appends_in_a_new_array", test_add_appends_in_a_new_array},
        {"add_twice_grows_twice", test_add_twice_grows_twice},
        {"message_past_a_full_group_is_found", test_message_past_a_full_group_is_found},
        {"unknown_message_refused", test_unknown_message_refused},
        {"thread_without_a_list_refused", test_thread_without_a_list_refused},
        {"message_already_shown_refused", test_message_already_shown_refused},
        {"no_tables_refused", test_no_tables_refused},
        {"no_dictionary_refused", test_no_dictionary_refused},
        {"two_dictionaries_refused", test_two_dictionaries_refused},
        {"heap_not_as_expected_refused", test_heap_not_as_expected_refused},
        {"only_readable_heap_is_searched", test_only_readable_heap_is_searched},
        {"list_in_another_heap", test_list_in_another_heap},
        {"old_array_marks_no_card", test_old_array_marks_no_card},
        {"list_that_moved_is_found_again", test_list_that_moved_is_found_again},
        {"list_that_changed_meanwhile_is_left", test_list_that_changed_meanwhile_is_left},
        {"thread_with_no_free_slot_refused", test_thread_with_no_free_slot_refused},
        {"saved_slots_not_as_expected_refused", test_saved_slots_not_as_expected_refused},
        {"holder_at_the_end_of_the_heap_counts", test_holder_at_the_end_of_the_heap_counts},
        {"save_array_nothing_holds_is_ignored", test_save_array_nothing_holds_is_ignored},
        {"saved_slots_that_moved_are_found_again", test_saved_slots_that_moved_are_found_again},
        {"saved_slots_in_a_block_or_young", test_saved_slots_in_a_block_or_young},
        {"large_object_flags_are_not_its_size", test_large_object_flags_are_not_its_size},
        {"no_array_refused", test_no_array_refused},
        {"unexpected_array_turns_the_native_off", test_unexpected_array_turns_the_native_off},
        {"argument_and_thread_checks", test_argument_and_thread_checks},
#if defined(_WIN32) && defined(_MSC_VER)
        {"fault_gives_heap_back_and_disables", test_fault_gives_heap_back_and_disables},
        {"fault_in_lock_gives_heap_back", test_fault_in_lock_gives_heap_back},
        {"fault_while_searching_disables", test_fault_while_searching_disables},
#endif
        {"addresses_from_profile", test_addresses_from_profile},
        {"addresses_from_located_code", test_addresses_from_located_code},
    };
    int failed = 0;
    for (const Test& test : tests) {
        if (!test.run()) {
            std::fprintf(stderr, "FAILED: %s\n", test.name);
            ++failed;
        }
    }
    if (failed == 0)
        std::printf("text messages: %zu tests passed\n", std::size(tests));
    return failed == 0 ? 0 : 1;
}
