// Tests for the C ABI layer: the exported stubs, error reporting, exception to
// status mapping, struct_size handling and handle tables. Rules under test are
// in docs/contracts/storage-abi.md.

#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <future>
#include <memory>
#include <new>
#include <ostream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include "capi/error.h"
#include "capi/handle_table.h"
#include "capi/struct_io.h"
#include "tstore/tstore.h"

namespace {

using tstore::capi::HandleState;
using tstore::capi::HandleTable;

// A tstore_error filled with a byte pattern, to detect which fields a call
// writes.
tstore_error poisoned_error() {
  tstore_error err;
  std::memset(&err, 0xAB, sizeof err);
  return err;
}

bool is_poisoned(const tstore_error& err) {
  const tstore_error poisoned = poisoned_error();
  return std::memcmp(&err, &poisoned, sizeof err) == 0;
}

// Exported stubs

struct AbiCall {
  const char* name;
  std::function<tstore_status(tstore_error*)> call;
};

void PrintTo(const AbiCall& c, std::ostream* os) {
  *os << c.name;
}

const tstore_engine kEngine{};
const tstore_partition kPartition{};

// One entry per function in tstore.h except tstore_abi_version(). Calling each
// one here also proves the library defines and exports it.
const std::vector<AbiCall> kAbiCalls = {
    {"tstore_open", [](tstore_error* e) { return tstore_open(nullptr, nullptr, e); }},
    {"tstore_list_partitions",
     [](tstore_error* e) { return tstore_list_partitions(kEngine, nullptr, 0, nullptr, e); }},
    {"tstore_close", [](tstore_error* e) { return tstore_close(kEngine, e); }},
    {"tstore_set_time_ms", [](tstore_error* e) { return tstore_set_time_ms(kEngine, 0, e); }},
    {"tstore_partition_open",
     [](tstore_error* e) {
       return tstore_partition_open(kEngine, nullptr, 0, 0, nullptr, nullptr, nullptr, e);
     }},
    {"tstore_partition_update_config",
     [](tstore_error* e) { return tstore_partition_update_config(kPartition, nullptr, e); }},
    {"tstore_partition_close",
     [](tstore_error* e) { return tstore_partition_close(kPartition, e); }},
    {"tstore_partition_delete",
     [](tstore_error* e) { return tstore_partition_delete(kEngine, nullptr, 0, 0, e); }},
    {"tstore_partition_get_info",
     [](tstore_error* e) { return tstore_partition_get_info(kPartition, nullptr, e); }},
    {"tstore_append",
     [](tstore_error* e) { return tstore_append(kPartition, nullptr, 0, nullptr, nullptr, e); }},
    {"tstore_read",
     [](tstore_error* e) { return tstore_read(kPartition, 0, 0, 0, 0, nullptr, 0, nullptr, e); }},
    {"tstore_read_region",
     [](tstore_error* e) {
       return tstore_read_region(kPartition, 0, 0, 0, 0, nullptr, nullptr, e);
     }},
    {"tstore_release_region", [](tstore_error* e) { return tstore_release_region(kEngine, 0, e); }},
    {"tstore_scan_headers",
     [](tstore_error* e) {
       return tstore_scan_headers(kPartition, 0, nullptr, 0, nullptr, nullptr, e);
     }},
    {"tstore_offset_for_timestamp",
     [](tstore_error* e) {
       return tstore_offset_for_timestamp(kPartition, 0, nullptr, nullptr, e);
     }},
    {"tstore_truncate_to", [](tstore_error* e) { return tstore_truncate_to(kPartition, 0, 0, e); }},
    {"tstore_truncate_fully_and_start_at",
     [](tstore_error* e) { return tstore_truncate_fully_and_start_at(kPartition, 0, e); }},
    {"tstore_set_stable_bounds",
     [](tstore_error* e) { return tstore_set_stable_bounds(kPartition, 0, 0, e); }},
    {"tstore_epoch_end_offset",
     [](tstore_error* e) { return tstore_epoch_end_offset(kPartition, 0, nullptr, nullptr, e); }},
    {"tstore_epoch_assign",
     [](tstore_error* e) { return tstore_epoch_assign(kPartition, 0, 0, e); }},
    {"tstore_checkpoint_hwm",
     [](tstore_error* e) { return tstore_checkpoint_hwm(kEngine, nullptr, 0, e); }},
    {"tstore_read_hwm_checkpoint",
     [](tstore_error* e) { return tstore_read_hwm_checkpoint(kEngine, nullptr, 0, nullptr, e); }},
    {"tstore_flush", [](tstore_error* e) { return tstore_flush(kPartition, 0, e); }},
    {"tstore_txnindex_append",
     [](tstore_error* e) { return tstore_txnindex_append(kPartition, nullptr, e); }},
    {"tstore_aborted_txns",
     [](tstore_error* e) { return tstore_aborted_txns(kPartition, 0, 0, nullptr, 0, nullptr, e); }},
    {"tstore_run_retention_once",
     [](tstore_error* e) { return tstore_run_retention_once(kEngine, e); }},
    {"tstore_run_cleaner_once",
     [](tstore_error* e) { return tstore_run_cleaner_once(kEngine, e); }},
    {"tstore_get_stats", [](tstore_error* e) { return tstore_get_stats(kEngine, nullptr, e); }},
    {"tstore_partition_get_stats",
     [](tstore_error* e) { return tstore_partition_get_stats(kPartition, nullptr, e); }},
};

class StubTest : public testing::TestWithParam<AbiCall> {};

TEST_P(StubTest, ReturnsNotImplementedAndFillsError) {
  tstore_error err = poisoned_error();
  EXPECT_EQ(GetParam().call(&err), TSTORE_ERR_NOT_IMPLEMENTED);
  EXPECT_EQ(err.code, TSTORE_ERR_NOT_IMPLEMENTED);
  EXPECT_EQ(err.os_error, 0);
  EXPECT_STREQ(err.message, (std::string(GetParam().name) + ": not implemented").c_str());
}

TEST_P(StubTest, AcceptsNullError) {
  EXPECT_EQ(GetParam().call(nullptr), TSTORE_ERR_NOT_IMPLEMENTED);
}

INSTANTIATE_TEST_SUITE_P(AllFunctions, StubTest, testing::ValuesIn(kAbiCalls),
                         [](const testing::TestParamInfo<AbiCall>& param_info) {
                           return std::string(param_info.param.name);
                         });

TEST(AbiVersion, MatchesHeader) {
  EXPECT_EQ(tstore_abi_version(), TSTORE_ABI_VERSION);
  EXPECT_EQ(tstore_abi_version() >> 16, TSTORE_ABI_VERSION_MAJOR);
  EXPECT_EQ(tstore_abi_version() & 0xffffu, TSTORE_ABI_VERSION_MINOR);
}

// Error buffers

TEST(SetError, FillsEveryField) {
  tstore_error err = poisoned_error();
  EXPECT_EQ(tstore::capi::set_error(&err, TSTORE_ERR_IO, "tstore_flush", "fsync failed", ENOSPC),
            TSTORE_ERR_IO);
  EXPECT_EQ(err.code, TSTORE_ERR_IO);
  EXPECT_EQ(err.os_error, ENOSPC);
  EXPECT_STREQ(err.message, "tstore_flush: fsync failed");
}

TEST(SetError, TruncatesLongMessagesAndTerminates) {
  tstore_error err = poisoned_error();
  const std::string detail(1000, 'x');
  tstore::capi::set_error(&err, TSTORE_ERR_INTERNAL, "fn", detail);
  ASSERT_EQ(std::strlen(err.message), std::size_t{TSTORE_ERROR_MESSAGE_SIZE - 1});
  EXPECT_EQ(std::string(err.message, 4), "fn: ");
  EXPECT_EQ(err.message[TSTORE_ERROR_MESSAGE_SIZE - 1], '\0');
}

TEST(SetError, MessageOfExactCapacityIsNotTruncated) {
  tstore_error err = poisoned_error();
  const std::string detail(TSTORE_ERROR_MESSAGE_SIZE - 1, 'y');
  tstore::capi::set_error(&err, TSTORE_ERR_INTERNAL, "", detail);
  EXPECT_EQ(std::string(err.message), detail);
}

TEST(SetError, NullErrorOnlyReturnsCode) {
  EXPECT_EQ(tstore::capi::set_error(nullptr, TSTORE_ERR_CORRUPT, "fn", "bad crc"),
            TSTORE_ERR_CORRUPT);
}

// Status mapping

tstore_status run_guarded(tstore_error* err, const std::function<tstore_status()>& body) {
  return tstore::capi::guard(err, "fn", body);
}

TEST(Guard, SuccessLeavesErrorUntouched) {
  tstore_error err = poisoned_error();
  EXPECT_EQ(run_guarded(&err, [] { return TSTORE_OK; }), TSTORE_OK);
  EXPECT_TRUE(is_poisoned(err));
}

TEST(Guard, ReturnedStatusPassesThrough) {
  tstore_error err = poisoned_error();
  EXPECT_EQ(run_guarded(&err,
                        [&] {
                          return tstore::capi::set_error(&err, TSTORE_ERR_OFFSET_OUT_OF_RANGE, "fn",
                                                         "offset 9 > LEO 4");
                        }),
            TSTORE_ERR_OFFSET_OUT_OF_RANGE);
  EXPECT_STREQ(err.message, "fn: offset 9 > LEO 4");
}

TEST(Guard, ReturnedFailureWithoutDetailStillFillsError) {
  tstore_error err = poisoned_error();
  EXPECT_EQ(run_guarded(&err, [] { return TSTORE_ERR_CORRUPT; }), TSTORE_ERR_CORRUPT);
  EXPECT_EQ(err.code, TSTORE_ERR_CORRUPT);
  EXPECT_EQ(err.os_error, 0);
  EXPECT_STREQ(err.message, "fn: no detail");
}

TEST(Guard, ErrorCodeAlwaysMatchesReturnedStatus) {
  tstore_error err = poisoned_error();
  EXPECT_EQ(run_guarded(&err,
                        [&] {
                          tstore::capi::set_error(&err, TSTORE_ERR_IO, "fn", "write failed");
                          return TSTORE_ERR_CORRUPT;
                        }),
            TSTORE_ERR_CORRUPT);
  EXPECT_EQ(err.code, TSTORE_ERR_CORRUPT);
}

// Callers need not initialise the error (`tstore_error err;`), so guard must
// not read err->code as a value before writing it. Sanitizers do not flag a
// plain copy of an indeterminate value, so this documents the case and checks
// that guard still fills the error on failure.
TEST(Guard, UninitialisedErrorIsAllowed) {
  tstore_error err;  // NOLINT(cppcoreguidelines-pro-type-member-init): deliberately uninitialised
  EXPECT_EQ(run_guarded(&err, [] { return TSTORE_OK; }), TSTORE_OK);
  EXPECT_EQ(run_guarded(&err, [] { return TSTORE_ERR_CORRUPT; }), TSTORE_ERR_CORRUPT);
  EXPECT_EQ(err.code, TSTORE_ERR_CORRUPT);
  EXPECT_STREQ(err.message, "fn: no detail");
}

TEST(Guard, NullErrorIsAllowed) {
  EXPECT_EQ(run_guarded(nullptr, [] { return TSTORE_ERR_CORRUPT; }), TSTORE_ERR_CORRUPT);
  EXPECT_EQ(run_guarded(nullptr, [] { return TSTORE_OK; }), TSTORE_OK);
}

TEST(Guard, ErrorExceptionKeepsItsCodeAndOsError) {
  tstore_error err = poisoned_error();
  EXPECT_EQ(run_guarded(&err,
                        []() -> tstore_status {
                          throw tstore::capi::Error(TSTORE_ERR_CORRUPT, "bad crc at 4096");
                        }),
            TSTORE_ERR_CORRUPT);
  EXPECT_EQ(err.code, TSTORE_ERR_CORRUPT);
  EXPECT_EQ(err.os_error, 0);
  EXPECT_STREQ(err.message, "fn: bad crc at 4096");
}

TEST(Guard, OsErrorBecomesIoWithErrno) {
  tstore_error err = poisoned_error();
  EXPECT_EQ(run_guarded(&err,
                        []() -> tstore_status {
                          throw std::system_error(ENOSPC, std::generic_category(), "write");
                        }),
            TSTORE_ERR_IO);
  EXPECT_EQ(err.os_error, ENOSPC);
}

TEST(Guard, NonOsSystemErrorIsInternal) {
  tstore_error err = poisoned_error();
  EXPECT_EQ(run_guarded(&err,
                        []() -> tstore_status {
                          throw std::system_error(std::make_error_code(std::future_errc::no_state));
                        }),
            TSTORE_ERR_INTERNAL);
  EXPECT_EQ(err.os_error, 0);
}

TEST(Guard, BadAllocIsInternal) {
  tstore_error err = poisoned_error();
  EXPECT_EQ(run_guarded(&err, []() -> tstore_status { throw std::bad_alloc(); }),
            TSTORE_ERR_INTERNAL);
  EXPECT_STREQ(err.message, "fn: out of memory");
}

TEST(Guard, OtherExceptionsAreInternal) {
  tstore_error err = poisoned_error();
  EXPECT_EQ(run_guarded(&err, []() -> tstore_status { throw std::logic_error("bug"); }),
            TSTORE_ERR_INTERNAL);
  EXPECT_STREQ(err.message, "fn: bug");
  EXPECT_EQ(run_guarded(&err, []() -> tstore_status { throw 42; }), TSTORE_ERR_INTERNAL);
  EXPECT_STREQ(err.message, "fn: unknown exception");
}

}  // namespace

// struct_size handling, on a struct that grew from 8 bytes (version 1) to 16
// (version 2), as a real ABI struct would.

struct GrowingStruct {
  uint32_t struct_size;
  int32_t a;  // version 1
  int64_t b;  // added in version 2; 0 means "behave as version 1"
};

struct GrowingStructV1 {
  uint32_t struct_size;
  int32_t a;
};

template <>
inline constexpr std::uint32_t tstore::capi::kFirstPublishedSize<GrowingStruct> =
    sizeof(GrowingStructV1);

namespace {

using tstore::capi::load_struct;
using tstore::capi::store_struct;

TEST(StructSize, CurrentAbiStructsAreFirstPublishedAtTheirSize) {
  EXPECT_EQ(tstore::capi::kFirstPublishedSize<tstore_config>, sizeof(tstore_config));
  EXPECT_EQ(tstore::capi::kFirstPublishedSize<tstore_append_result>, sizeof(tstore_append_result));
}

TEST(StructSize, LoadFromOlderCallerZeroesNewFields) {
  const GrowingStructV1 old_caller{sizeof(GrowingStructV1), 7};
  GrowingStruct loaded;
  std::memset(&loaded, 0xAB, sizeof loaded);
  ASSERT_TRUE(load_struct(reinterpret_cast<const GrowingStruct*>(&old_caller), &loaded));
  EXPECT_EQ(loaded.a, 7);
  EXPECT_EQ(loaded.b, 0);
}

TEST(StructSize, LoadFromNewerCallerReadsOnlyKnownFields) {
  struct Newer {
    GrowingStruct known;
    int64_t unknown;
  };
  const Newer newer_caller{{sizeof(Newer), 7, 9}, 11};
  GrowingStruct loaded{};
  ASSERT_TRUE(load_struct(&newer_caller.known, &loaded));
  EXPECT_EQ(loaded.a, 7);
  EXPECT_EQ(loaded.b, 9);
}

TEST(StructSize, LoadRejectsSizeBelowFirstPublished) {
  const GrowingStruct too_small{4, 7, 9};
  GrowingStruct loaded{};
  EXPECT_FALSE(load_struct(&too_small, &loaded));
  const GrowingStruct zero{0, 7, 9};
  EXPECT_FALSE(load_struct(&zero, &loaded));
}

TEST(StructSize, LoadRejectsNull) {
  GrowingStruct loaded{};
  EXPECT_FALSE(load_struct<GrowingStruct>(nullptr, &loaded));
}

TEST(StructSize, StoreToOlderCallerWritesOnlyItsBytes) {
  // The caller's struct is version 1, followed by memory it owns.
  struct CallerMemory {
    GrowingStructV1 result;
    uint8_t after[8];
  };
  CallerMemory memory;
  std::memset(&memory, 0xAB, sizeof memory);
  memory.result.struct_size = sizeof(GrowingStructV1);

  ASSERT_TRUE(store_struct(GrowingStruct{sizeof(GrowingStruct), 7, 9},
                           reinterpret_cast<GrowingStruct*>(&memory.result)));
  EXPECT_EQ(memory.result.struct_size, sizeof(GrowingStructV1));
  EXPECT_EQ(memory.result.a, 7);
  for (const uint8_t byte : memory.after) {
    EXPECT_EQ(byte, 0xAB);
  }
}

TEST(StructSize, StoreRejectsSizeBelowFirstPublished) {
  GrowingStruct out{2, -1, -1};
  EXPECT_FALSE(store_struct(GrowingStruct{sizeof(GrowingStruct), 7, 9}, &out));
  EXPECT_EQ(out.a, -1);
}

TEST(StructSize, StoreRejectsNull) {
  EXPECT_FALSE(store_struct<GrowingStruct>(GrowingStruct{sizeof(GrowingStruct), 7, 9}, nullptr));
}

// Handle tables

TEST(HandleTable, IdsAreNeverZeroAndFindTheirObject) {
  HandleTable<int> table;
  const uint64_t id = table.insert(std::make_shared<int>(5));
  EXPECT_NE(id, 0u);
  HandleState state{};
  const std::shared_ptr<int> found = table.find(id, state);
  EXPECT_EQ(state, HandleState::kLive);
  ASSERT_NE(found, nullptr);
  EXPECT_EQ(*found, 5);
}

TEST(HandleTable, UseAfterRemoveReportsClosed) {
  HandleTable<int> table;
  const uint64_t id = table.insert(std::make_shared<int>(5));
  HandleState state{};
  ASSERT_NE(table.remove(id, state), nullptr);
  EXPECT_EQ(table.find(id, state), nullptr);
  EXPECT_EQ(state, HandleState::kClosed);
  EXPECT_EQ(table.remove(id, state), nullptr);
  EXPECT_EQ(state, HandleState::kClosed);
}

TEST(HandleTable, ReusedSlotDoesNotReviveOldHandle) {
  HandleTable<int> table;
  const uint64_t old_id = table.insert(std::make_shared<int>(1));
  HandleState state{};
  table.remove(old_id, state);
  const uint64_t new_id = table.insert(std::make_shared<int>(2));

  EXPECT_NE(new_id, old_id);
  EXPECT_EQ(new_id & 0xffff'ffffu, old_id & 0xffff'ffffu) << "the slot should be reused";
  EXPECT_EQ(table.find(old_id, state), nullptr);
  EXPECT_EQ(state, HandleState::kClosed);
  ASSERT_NE(table.find(new_id, state), nullptr);
  EXPECT_EQ(*table.find(new_id, state), 2);
}

TEST(HandleTable, UnissuedIdsAreInvalid) {
  HandleTable<int> table;
  HandleState state{};
  EXPECT_EQ(table.find(0, state), nullptr);
  EXPECT_EQ(state, HandleState::kInvalid);
  const uint64_t id = table.insert(std::make_shared<int>(1));
  EXPECT_EQ(table.find(id + 1, state), nullptr);  // a slot that does not exist
  EXPECT_EQ(state, HandleState::kInvalid);
  EXPECT_EQ(table.find(id + (uint64_t{1} << 32), state), nullptr);  // a future generation
  EXPECT_EQ(state, HandleState::kInvalid);
}

TEST(HandleTable, RemovedObjectOutlivesItsHandleWhileInUse) {
  HandleTable<int> table;
  const uint64_t id = table.insert(std::make_shared<int>(3));
  HandleState state{};
  const std::shared_ptr<int> in_use = table.find(id, state);
  table.remove(id, state);
  EXPECT_EQ(*in_use, 3);
  EXPECT_EQ(table.size(), 0u);
}

TEST(HandleTable, NullObjectIsRejected) {
  HandleTable<int> table;
  EXPECT_THROW(table.insert(nullptr), std::invalid_argument);
  EXPECT_EQ(table.size(), 0u);
}

// Every thread that calls into the library shares one table. Each thread
// repeatedly inserts, looks up and removes its own objects while also looking
// up ids other threads are inserting and removing. A live result must always
// be the object its id was issued for; slots are reused constantly, so a
// generation bug shows up as one thread seeing another's object. The tsan
// preset also checks the table for data races.
TEST(HandleTable, ConcurrentUseNeverReturnsAnotherIdsObject) {
  struct Object {
    std::atomic<uint64_t> id{0};  // set right after insert
  };
  constexpr std::size_t kThreads = 16;
  constexpr std::size_t kIterations = 2000;

  HandleTable<Object> table;
  std::array<std::atomic<uint64_t>, kThreads> latest{};  // each thread's newest id
  std::atomic<std::size_t> errors{0};

  const auto worker = [&](std::size_t thread) {
    for (std::size_t i = 0; i < kIterations; ++i) {
      const auto object = std::make_shared<Object>();
      const uint64_t id = table.insert(object);
      object->id.store(id, std::memory_order_release);
      latest[thread].store(id, std::memory_order_release);

      HandleState state{};
      if (table.find(id, state) != object || state != HandleState::kLive) {
        ++errors;
      }

      const uint64_t other = latest[(thread + 1 + i) % kThreads].load(std::memory_order_acquire);
      if (other != 0) {
        if (const auto found = table.find(other, state)) {
          const uint64_t found_id = found->id.load(std::memory_order_acquire);
          if (state != HandleState::kLive || (found_id != 0 && found_id != other)) {
            ++errors;
          }
        } else if (state != HandleState::kClosed) {
          ++errors;  // the id was issued, so it is live or closed, never invalid
        }
      }

      if (table.remove(id, state) != object || table.find(id, state) != nullptr ||
          state != HandleState::kClosed) {
        ++errors;
      }
    }
  };

  {
    std::vector<std::jthread> threads;
    threads.reserve(kThreads);
    for (std::size_t t = 0; t < kThreads; ++t) {
      threads.emplace_back(worker, t);
    }
  }  // joins every thread

  EXPECT_EQ(errors.load(), 0u);
  EXPECT_EQ(table.size(), 0u);
}

}  // namespace
