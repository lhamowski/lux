#include "test_case.hpp"

#include <lux/utils/memory_arena.hpp>

#include <catch2/catch_all.hpp>

#include <vector>

LUX_TEST_CASE("memory_arena", "reuses returned blocks up to the pool size and capacity limits", "[utils][memory_arena]")
{
    SECTION("Growable arena allocates and reuses memory")
    {
        auto arena = lux::make_growable_memory_arena(3, 100); // initial size 3, each item reserves 100 bytes

        auto mem1 = arena->get(150);
        REQUIRE(mem1->capacity() == 150);
        REQUIRE(mem1->size() == 150);

        auto mem2 = arena->get(50);
        REQUIRE(mem2->capacity() == 100);
        REQUIRE(mem2->size() == 50);

        auto mem3 = arena->get(150);
        REQUIRE(mem3->capacity() == 150);
        REQUIRE(mem3->size() == 150);

        mem1.reset(); // Return to arena

        // Check that we reuse the memory
        auto mem4 = arena->get(50);
        REQUIRE(mem4->capacity() == 150); // Reused memory should have the same capacity as mem1, we don't shrink it
        REQUIRE(mem4->size() == 50);      // Size should be as requested
    }
}

LUX_TEST_CASE("memory_arena", "frees returned blocks above the pool size or capacity limit", "[utils][memory_arena]")
{
    SECTION("Blocks returned beyond the pool size limit are freed")
    {
        const auto arena{lux::make_growable_memory_arena(0, 16, 2, 1024)};

        auto mem1{arena->get(8)};
        auto mem2{arena->get(8)};
        auto mem3{arena->get(8)};
        REQUIRE(arena->pooled_count() == 0);

        mem1.reset();
        mem2.reset();
        mem3.reset();
        CHECK(arena->pooled_count() == 2);
    }

    SECTION("Block grown above the capacity limit is freed instead of pooled")
    {
        const auto arena{lux::make_growable_memory_arena(1, 16, 4, 1024)};

        auto large{arena->get(4096)};
        REQUIRE(arena->pooled_count() == 0);
        large.reset();
        CHECK(arena->pooled_count() == 0);

        auto small{arena->get(8)};
        CHECK(small->capacity() < 4096);
    }

    SECTION("Two-argument factory keeps blocks up to the default capacity limit")
    {
        using arena_type = lux::growable_memory_arena<std::vector<std::byte>>;
        const auto arena{lux::make_growable_memory_arena(1, 100)};

        auto huge{arena->get(arena_type::default_min_item_capacity + 1)};
        huge.reset();
        CHECK(arena->pooled_count() == 0);

        auto fits{arena->get(arena_type::default_min_item_capacity)};
        fits.reset();
        CHECK(arena->pooled_count() == 1);
    }

    SECTION("Block outliving its arena is freed")
    {
        auto arena{lux::make_growable_memory_arena(1, 16)};
        auto mem{arena->get(8)};
        arena.reset();
        mem.reset(); // Must not touch the destroyed arena
        CHECK(mem == nullptr);
    }
}
