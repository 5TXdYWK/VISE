#pragma once

// VISE::_ADD_TEXT_MESSAGE: show one of the game's text messages in the phone,
// at the end of the thread it belongs to.
//
// The messages the phone shows are script state: one list of message hashes
// per thread, held in a dictionary on the game's script heap. The game builds
// the lists from the save when it loads one, each exactly as long as it needs
// to be, so a new message needs a longer list. VISE makes one the way the
// game's own code would: with the list's heap made the current one and its
// lock held, it has the script runtime make a new array one longer, copies
// the list over, adds the message and points the list at the new array (with
// the card mark the collector needs). The old array is left to the collector.
//
// Nothing is written to the save: the message is there until the game loads a
// save again. A mod that wants it to stay adds it again after a load.
//
// What the native refuses (it then changes nothing and returns false):
//   - a hash that is not a message in the game's tables;
//   - a thread the player has no messages in yet (it has no list);
//   - a message the thread already shows;
//   - any time the lists cannot be told apart for certain (no save loaded, or
//     more than one dictionary of them in the heap).
// Every object is found again on every call, by the type ids the script
// runtime gives its classes, and checked before anything is written.
// The addresses come from the profile's hooks.text_messages (see
// vise::core::TextMessagesHook).
//
// Lua:
//   vise.native.call("VISE::_ADD_TEXT_MESSAGE", "u32->b", message)
//     message  the hash of a message in the game's text message tables.
//     true when the thread now ends with the message.
// The message's words are a text label, so VISE::_SET_TEXT_LABEL can give it
// a mod's own words first.

#include <vise.h>
#include <vise/fault_guard.hpp>
#include <vise/native_registry.hpp>
#include <vise/profile.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>

namespace vise::core {

inline constexpr uint64_t text_message_add_native_hash = 0x5649534554584D31ull; // "VISETXM1"
inline constexpr const char* text_message_add_native_name = "VISE::_ADD_TEXT_MESSAGE";
inline constexpr uint32_t text_message_add_native_args = 1u;

// The game's script heap and the objects in it, as the game lays them out.
namespace script_heap {

// What the game's write barrier takes as the heap, from its base.
inline constexpr uint64_t span = 0x1000000ull;
// The young part, from its own base: [young, young + young_last].
inline constexpr uint64_t young_last = 0x1FFFFFull;
// One card byte covers this many bytes of heap (as a shift).
inline constexpr unsigned card_shift = 9u;
inline constexpr std::size_t heap_count = 3u;
// Old objects sit in blocks of this size; a block starts with a header.
inline constexpr uint64_t block_size = 0x4000ull;
// Block header: the heap that owns the block, plus block_owner_bias.
inline constexpr std::size_t block_owner = 0x18u;
inline constexpr uint64_t block_owner_bias = 0x100ull;
// Heap object: where its young objects go, and its own index.
inline constexpr std::size_t heap_young_begin = 0x48u;
inline constexpr std::size_t heap_young_end = 0x50u;
inline constexpr std::size_t heap_index = 0x3988u;

// Any object starts with its class; a class holds its type id.
inline constexpr std::size_t class_type_id = 0x10u;

// Array: class (always the array type), length, capacity, element size,
// flags, element class, then the elements.
inline constexpr std::size_t array_length = 0x08u;
inline constexpr std::size_t array_capacity = 0x0Cu;
inline constexpr std::size_t array_element_size = 0x10u;
inline constexpr std::size_t array_element_class = 0x20u;
inline constexpr std::size_t array_elements = 0x28u;

// List: class, items array, size.
inline constexpr std::size_t list_items = 0x08u;
inline constexpr std::size_t list_size = 0x10u;

// Dictionary entry: hash code (key & 0x7FFFFFFF), next, key, value.
inline constexpr std::size_t entry_size = 24u;
inline constexpr std::size_t entry_hash_code = 0u;
inline constexpr std::size_t entry_key = 8u;
inline constexpr std::size_t entry_value = 16u;

} // namespace script_heap

// The classes of the phone's message lists, by type id.
inline constexpr uint64_t text_message_entries_type = 0x8E2D84BF0488A6DEull; // thread -> list entries
inline constexpr uint64_t text_message_list_type = 0x37FBC8516B7EF210ull;    // a thread's list
inline constexpr uint64_t text_message_items_type = 0x8DE04D5CD9552993ull;   // its u32 items
// A list longer than this is not one of the phone's.
inline constexpr uint32_t text_message_max_list = 4096u;

// The engine's text message tables: a flat hash map of messages.
namespace text_message_tables {
inline constexpr std::size_t groups = 0x20u;      // u32, a power of two
inline constexpr std::size_t group_data = 0x28u;  // the groups
inline constexpr uint32_t max_groups = 0x10000u;
inline constexpr std::size_t slots_per_group = 16u; // one control byte each, then the slots
inline constexpr std::size_t slot_size = 56u;       // key, padding, 48-byte record
inline constexpr std::size_t slot_message = 0x10u;  // the record's own hash
inline constexpr std::size_t slot_thread = 0x14u;   // the thread it belongs to
inline constexpr std::size_t group_size = slots_per_group + slots_per_group * slot_size;
} // namespace text_message_tables

// The game functions and data the native uses, at their addresses in the
// running game (or fakes, in tests).
struct TextMessagesGame {
    // Holds the engine's text message tables; null while none are loaded.
    void* const* tables = nullptr;
    // What every script array starts with (the array type).
    const void* array_type = nullptr;
    const uint64_t* heap_base = nullptr;
    const uint64_t* young_base = nullptr;
    uint8_t* const* card_table = nullptr;
    // script_heap::heap_count heap objects.
    void* const* heaps = nullptr;
    // Makes `heap` the calling thread's current heap; what was current goes
    // into `scope` (8 bytes) for leave_heap.
    void* (*enter_heap)(void* scope, int32_t heap) = nullptr;
    void (*leave_heap)(void* scope) = nullptr;
    // A new array in the current heap; capacity 0 means "as long as length".
    void* (*new_array)(uint32_t length, uint32_t capacity, void* element_class) = nullptr;
    // Take and give back the current heap's lock for the calling thread. The
    // collector waits for it, so nothing in that heap moves while it is held
    // (but for the collection new_array may run itself).
    void (*lock_heap)() = nullptr;
    void (*unlock_heap)() = nullptr;
};

// Fills `out` from a successful locate_code() run of
// hooks.text_messages.locate: each address field from the step of the same
// name. False when a field has no step.
bool text_messages_from_located(const LocatorResult& located, TextMessagesHook& out);

// Fills `out` with the hook's addresses relative to `image_base`. False when
// any of them is 0 or lies outside the image.
bool resolve_text_messages(const TextMessagesHook& hook, uint64_t image_base, uint32_t image_size,
                           TextMessagesGame& out) noexcept;

// What the native needs at run time; its `user`.
struct TextMessagesNative {
    TextMessagesGame game{};
    // True on a thread where the game's functions may be called (the game
    // script thread). Required.
    bool (*thread_ready)() noexcept = nullptr;
    // How many bytes from `address` on are readable memory of one allocation,
    // `max` at most. The script heap is searched no further. Required.
    std::size_t (*readable_from)(uint64_t address, std::size_t max) noexcept = nullptr;
    // Told about a fault in one step ("tables", "find", "enter_heap",
    // "lock_heap", "new_array", "write", "unlock_heap", "leave_heap").
    // Optional.
    void (*on_fault)(const char* step, const void* target, const FaultReport& report) noexcept =
        nullptr;
    // Set after any fault: the native then refuses every call.
    std::atomic<bool> disabled{false};
    std::mutex mutex; // one call at a time
};

vise_status_t text_message_add_native(void* user, NativeCallContext& ctx) noexcept;

} // namespace vise::core
