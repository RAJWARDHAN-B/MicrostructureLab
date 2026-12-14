#ifdef NDEBUG
#undef NDEBUG
#endif

#include "mlab/book/order_book.hpp"
#include "mlab/matching/matching_engine.hpp"

#include <array>
#include <cassert>
#include <cstddef>
#include <cstdlib>
#include <new>

namespace {

bool g_count_allocations = false;
std::size_t g_allocation_count = 0;

void record_allocation() noexcept {
    if (g_count_allocations) {
        ++g_allocation_count;
    }
}

void* allocate_aligned(std::size_t size, std::align_val_t alignment) {
    record_allocation();
    void* allocation = nullptr;
    const auto alignment_size = static_cast<std::size_t>(alignment);
    if (posix_memalign(&allocation, alignment_size, size == 0 ? alignment_size : size) != 0) {
        throw std::bad_alloc();
    }
    return allocation;
}

template <typename Book>
void test_dense_steady_state_operations_do_not_allocate() {
    Book book(8);
    assert(book.add(1, mlab::Side::Buy, 100, 10) == mlab::BookError::None);
    assert(book.add(2, mlab::Side::Buy, 100, 5) == mlab::BookError::None);
    assert(book.add(3, mlab::Side::Sell, 103, 7) == mlab::BookError::None);

    g_allocation_count = 0;
    g_count_allocations = true;
    const auto added = book.add(4, mlab::Side::Buy, 101, 4);
    const auto cancelled = book.cancel(1, 2);
    const auto executed = book.execute(2, 1);
    const auto replaced = book.replace(3, 5, 104, 6);
    const auto removed = book.remove(4);
    g_count_allocations = false;

    assert(added == mlab::BookError::None);
    assert(cancelled == mlab::BookError::None);
    assert(executed == mlab::BookError::None);
    assert(replaced == mlab::BookError::None);
    assert(removed == mlab::BookError::None);
    assert(g_allocation_count == 0);
}

void test_recentering_in_both_directions_preserves_fifo_without_allocating() {
    constexpr auto drift = static_cast<mlab::Price>(mlab::PriceLadder::kCenterSlot + 10U);
    mlab::OrderBook<> book(8);
    assert(book.add(1, mlab::Side::Buy, 0, 10) == mlab::BookError::None);
    assert(book.add(2, mlab::Side::Buy, 0, 5) == mlab::BookError::None);
    assert(book.add(3, mlab::Side::Buy, drift / 2, 7) == mlab::BookError::None);

    g_allocation_count = 0;
    g_count_allocations = true;
    const auto added = book.add(4, mlab::Side::Buy, drift, 1);
    const auto removed = book.remove(4);
    const auto replaced = book.replace(3, 5, -drift, 6);
    g_count_allocations = false;

    assert(added == mlab::BookError::None);
    assert(removed == mlab::BookError::None);
    assert(replaced == mlab::BookError::None);
    assert(g_allocation_count == 0);
    assert((book.best_bid() == mlab::BookLevel{0, 15, 2}));
    assert((book.level(mlab::Side::Buy, -drift) == mlab::BookLevel{-drift, 6, 1}));
    assert(!book.level(mlab::Side::Buy, drift / 2));
    assert(book.queue_position(2) == 10);
    assert(book.execute(1, 10) == mlab::BookError::None);
    assert(book.queue_position(2) == 0);
}

template <typename IndexPolicy>
void test_matching_engine_hot_path_does_not_allocate() {
    mlab::OrderBook<IndexPolicy> book(8);
    assert(book.add(1, mlab::Side::Sell, 101, 2) == mlab::BookError::None);
    mlab::MatchingEngine engine{book};
    std::array<mlab::ExecutionReport, 16> reports{};

    g_allocation_count = 0;
    g_count_allocations = true;
    const auto crossed = engine.submit(
        mlab::OrderRequest{.id = 2, .side = mlab::Side::Buy, .price = 101, .qty = 5},
        reports);
    const auto modified = engine.modify(2, 98, 4, reports);
    const auto cancelled = engine.cancel(2, reports);
    g_count_allocations = false;

    assert(crossed.status == mlab::ProcessStatus::Completed);
    assert(modified.status == mlab::ProcessStatus::Completed);
    assert(cancelled.status == mlab::ProcessStatus::Completed);
    assert(g_allocation_count == 0);
}

template <typename Book>
void test_sparse_levels_and_new_id_pages_do_not_allocate() {
    constexpr auto far = static_cast<mlab::Price>(mlab::PriceLadder::kSlotCount) * 2;
    constexpr auto distant_id = mlab::OrderId{1} << 40U;
    Book book(8);
    assert(book.add(1, mlab::Side::Sell, 0, 10) == mlab::BookError::None);

    g_allocation_count = 0;
    g_count_allocations = true;
    const auto added_far = book.add(distant_id, mlab::Side::Sell, far, 3);
    const auto added_farther = book.add(distant_id + 1U, mlab::Side::Sell, far + 5, 4);
    const auto replaced = book.replace(distant_id, distant_id * 2U, -far, 2);
    const auto executed = book.execute(distant_id + 1U, 4);
    const auto removed = book.remove(distant_id * 2U);
    g_count_allocations = false;

    assert(added_far == mlab::BookError::None);
    assert(added_farther == mlab::BookError::None);
    assert(replaced == mlab::BookError::None);
    assert(executed == mlab::BookError::None);
    assert(removed == mlab::BookError::None);
    assert(g_allocation_count == 0);
    assert((book.best_ask() == mlab::BookLevel{0, 10, 1}));
    assert(book.depth(mlab::Side::Sell, 4).size() == 1);
}

}  // namespace

void* operator new(std::size_t size) {
    record_allocation();
    if (void* allocation = std::malloc(size == 0 ? 1 : size)) {
        return allocation;
    }
    throw std::bad_alloc();
}

void* operator new[](std::size_t size) {
    record_allocation();
    if (void* allocation = std::malloc(size == 0 ? 1 : size)) {
        return allocation;
    }
    throw std::bad_alloc();
}

void* operator new(std::size_t size, std::align_val_t alignment) {
    return allocate_aligned(size, alignment);
}

void* operator new[](std::size_t size, std::align_val_t alignment) {
    return allocate_aligned(size, alignment);
}

void operator delete(void* allocation) noexcept {
    std::free(allocation);
}

void operator delete[](void* allocation) noexcept {
    std::free(allocation);
}

void operator delete(void* allocation, std::size_t) noexcept {
    std::free(allocation);
}

void operator delete[](void* allocation, std::size_t) noexcept {
    std::free(allocation);
}

void operator delete(void* allocation, std::align_val_t) noexcept {
    std::free(allocation);
}

void operator delete[](void* allocation, std::align_val_t) noexcept {
    std::free(allocation);
}

void operator delete(void* allocation, std::size_t, std::align_val_t) noexcept {
    std::free(allocation);
}

void operator delete[](void* allocation, std::size_t, std::align_val_t) noexcept {
    std::free(allocation);
}

int main() {
    test_dense_steady_state_operations_do_not_allocate<
        mlab::OrderBook<mlab::OpenAddressingIndex>>();
    test_dense_steady_state_operations_do_not_allocate<
        mlab::OrderBook<mlab::PagedDirectIndex>>();
    test_recentering_in_both_directions_preserves_fifo_without_allocating();
    test_matching_engine_hot_path_does_not_allocate<mlab::OpenAddressingIndex>();
    test_matching_engine_hot_path_does_not_allocate<mlab::PagedDirectIndex>();
    test_sparse_levels_and_new_id_pages_do_not_allocate<
        mlab::OrderBook<mlab::OpenAddressingIndex>>();
    test_sparse_levels_and_new_id_pages_do_not_allocate<
        mlab::OrderBook<mlab::PagedDirectIndex>>();
}
