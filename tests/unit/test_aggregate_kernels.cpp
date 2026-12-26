#include "test_framework.hpp"
#include "onyx/kernels/aggregate.cuh"
#include <vector>
#include <stdexcept>
#include <cmath>

namespace onyx::kernels {
template <typename T>
void launch_scalar_aggregate(
    const T* data, const uint8_t* null_bitmap, size_t num_rows,
    double* out_sum, uint64_t* out_count, cudaStream_t stream);
template <typename KeyType, typename ValType>
void launch_grouped_aggregate(
    const KeyType* group_keys, const ValType* values,
    const uint8_t* null_bitmap, size_t num_rows,
    std::vector<GroupAggregateSlot>& out_table, cudaStream_t stream);
}


ONYX_TEST(ScalarAggregateSum) {
    std::vector<int32_t> data = {10, 20, 30, 40, 50};
    double sum = 0.0;
    uint64_t count = 0;

    onyx::kernels::launch_scalar_aggregate<int32_t>(
        data.data(), nullptr, data.size(), &sum, &count, nullptr);

    ONYX_ASSERT_EQ(count, 5);
    ONYX_ASSERT(std::abs(sum - 150.0) < 1e-6);
}

ONYX_TEST(GroupedAggregateReusedOutputClearsEmptyInput) {
    std::vector<int32_t> keys = {1, 2, 1};
    std::vector<int32_t> values = {10, 20, 40};
    std::vector<onyx::kernels::GroupAggregateSlot> table;
    onyx::kernels::launch_grouped_aggregate<int32_t, int32_t>(
        keys.data(), values.data(), nullptr, keys.size(), table, nullptr);
    uint64_t count = 0;
    double sum = 0.0;
    for (const auto& slot : table) {
        count += slot.count;
        sum += slot.sum;
    }
    ONYX_ASSERT_EQ(count, 3);
    ONYX_ASSERT(std::abs(sum - 70.0) < 1e-6);

    onyx::kernels::launch_grouped_aggregate<int32_t, int32_t>(
        nullptr, nullptr, nullptr, 0, table, nullptr);
    ONYX_ASSERT(table.empty());

    onyx::kernels::launch_grouped_aggregate<int32_t, int32_t>(
        keys.data(), values.data(), nullptr, keys.size(), table, nullptr);
    count = 0;
    sum = 0.0;
    for (const auto& slot : table) {
        count += slot.count;
        sum += slot.sum;
    }
    ONYX_ASSERT_EQ(count, 3);
    ONYX_ASSERT(std::abs(sum - 70.0) < 1e-6);
}
