#pragma once

#include "natives.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace vise_menu::wardrobe_logic {

// Story protagonist base body item hashes in the inventory wardrobe tree.
// These must never be unequipped when stripping clothing slots.
inline constexpr uint32_t kWardrobeBodyMaleItem   = 0x28B9713Fu;
inline constexpr uint32_t kWardrobeBodyFemaleItem = 0xF31883A7u;

[[nodiscard]] inline constexpr bool is_wardrobe_body_item(uint32_t item_hash) noexcept {
    return item_hash == kWardrobeBodyMaleItem || item_hash == kWardrobeBodyFemaleItem;
}

[[nodiscard]] inline constexpr bool is_full_body_wardrobe_category(uint16_t cat) noexcept {
    return cat == 7u || cat == 8u || cat == 9u || cat == 29u;
}

[[nodiscard]] inline constexpr bool is_top_or_bottom_wardrobe_category(uint16_t cat) noexcept {
    return (cat <= 6u) || (cat >= 10u && cat <= 14u);
}

// Strip tags that visually overlap full-body outfits (jumpsuits, dresses, uniforms).
[[nodiscard]] inline constexpr bool strip_tag_affects_full_body(uint32_t tag_hash) noexcept {
    return (tag_hash == natives::joaat32("outfits")) ||
           (tag_hash == natives::joaat32("shirts_full")) ||
           (tag_hash == natives::joaat32("pants"));
}

[[nodiscard]] inline constexpr bool wardrobe_category_matches_strip_tag(
    uint32_t tag_hash,
    uint16_t cat) noexcept {
    if (tag_hash == natives::joaat32("outfits")) {
        return is_full_body_wardrobe_category(cat);
    }
    if (tag_hash == natives::joaat32("hats")) {
        return cat == 17u || cat == 18u;
    }
    if (tag_hash == natives::joaat32("eyewear")) {
        return cat == 20u;
    }
    if (tag_hash == natives::joaat32("masks")) {
        return cat == 19u;
    }
    if (tag_hash == natives::joaat32("shirts_full")) {
        return cat == 0u || cat == 1u || cat == 2u || cat == 3u || cat == 6u;
    }
    if (tag_hash == natives::joaat32("coats")) {
        return cat == 4u || cat == 5u;
    }
    if (tag_hash == natives::joaat32("pants")) {
        return cat >= 10u && cat <= 14u;
    }
    if (tag_hash == natives::joaat32("boots")) {
        return cat == 15u || cat == 16u;
    }
    if (tag_hash == natives::joaat32("accessories")) {
        return cat == 21u || cat == 26u || cat == 27u || cat == 28u;
    }
    if (tag_hash == natives::joaat32("jewelry")) {
        return cat >= 22u && cat <= 25u;
    }
    return false;
}

[[nodiscard]] inline constexpr bool wardrobe_category_should_strip(
    uint32_t tag_hash,
    uint16_t cat) noexcept {
    return wardrobe_category_matches_strip_tag(tag_hash, cat) ||
           (strip_tag_affects_full_body(tag_hash) && is_full_body_wardrobe_category(cat));
}

// Selects the wardrobe container index from a range of elements exposing `.is_male`:
// - When `want_male >= 0` (explicitly requesting Jason=1 or Lucia=0), requires an exact
//   `containers[i].is_male == want_is_male` match and returns `std::nullopt` if none exists.
//   Never silently falls back to the other protagonist's wardrobe.
// - When `want_male < 0` (auto-detect active protagonist), prefers `resolved_is_male` and
//   falls back to index 0 only if no exact match is present.
template <typename ContainerRange>
[[nodiscard]] inline std::optional<std::size_t> select_wardrobe_container_index(
    const ContainerRange& containers,
    int want_male,
    bool resolved_is_male) noexcept {
    if (containers.empty()) {
        return std::nullopt;
    }
    const bool want_is_male = (want_male >= 0) ? (want_male != 0) : resolved_is_male;
    for (std::size_t i = 0u; i < containers.size(); ++i) {
        if (containers[i].is_male == want_is_male) {
            return i;
        }
    }
    if (want_male >= 0) {
        return std::nullopt;
    }
    return std::size_t{0u};
}

struct WardrobeStripPlan {
    std::vector<std::size_t> item_indices;
    bool affects_full_body = false;
    bool should_clear_story_overrides = false;
};

// Plans which worn inventory rows (exposing `.worn` and `.item_hash`) should be unequipped
// for `tag_hash`. Always includes worn full-body outfits whenever `affects_full_body` is true
// (even when a layered shirt or pair of pants also matched), without double-listing items.
template <typename ItemRange, typename CategoryLookup>
[[nodiscard]] inline WardrobeStripPlan plan_wardrobe_strip(
    const ItemRange& items,
    uint32_t tag_hash,
    bool clear_story_overrides,
    CategoryLookup&& lookup_category) {
    WardrobeStripPlan plan{};
    if (tag_hash == 0u) {
        return plan;
    }
    plan.affects_full_body = strip_tag_affects_full_body(tag_hash);
    for (std::size_t i = 0u; i < items.size(); ++i) {
        const auto& item = items[i];
        if (!item.worn || is_wardrobe_body_item(item.item_hash)) {
            continue;
        }
        const std::optional<uint16_t> cat = lookup_category(item.item_hash);
        if (cat.has_value() && wardrobe_category_should_strip(tag_hash, *cat)) {
            plan.item_indices.push_back(i);
        }
    }
    plan.should_clear_story_overrides =
        clear_story_overrides && (!plan.item_indices.empty() || plan.affects_full_body);
    return plan;
}

} // namespace vise_menu::wardrobe_logic
