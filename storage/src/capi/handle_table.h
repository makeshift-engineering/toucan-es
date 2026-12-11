// The table behind tstore_engine and tstore_partition handles. A handle id is
// a slot index plus that slot's generation, never a pointer:
//
//   bits 63..32  generation (starts at 1, so 0 is never a valid id)
//   bits 31..0   slot index
//
// Removing an object bumps its slot's generation, so an old id for that slot
// reports "closed" and can never reach an object that later reuses the slot.
#ifndef TSTORE_CAPI_HANDLE_TABLE_H_
#define TSTORE_CAPI_HANDLE_TABLE_H_

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <stdexcept>
#include <utility>
#include <vector>

namespace tstore::capi {

enum class HandleState {
  kLive,     // the id refers to an object in the table
  kClosed,   // the id was valid, but its object has been removed
  kInvalid,  // the id was never issued by this table
};

// Thread-safe. Objects are shared_ptrs, so a call that looked one up keeps it
// alive even if another thread removes it meanwhile.
template <typename T>
class HandleTable {
 private:
  // Declared before the members below, which need its complete type.
  struct Slot {
    std::uint32_t generation = 1;
    std::shared_ptr<T> object;
  };

  mutable std::shared_mutex mutex_;
  std::vector<Slot> slots_;
  std::vector<std::uint32_t> free_;
  std::size_t live_ = 0;  // not slots_.size() - free_.size(): retired slots are neither

 public:
  // Adds object and returns its id, which is never 0. Throws
  // std::invalid_argument if object is null: an empty slot means "closed".
  std::uint64_t insert(std::shared_ptr<T> object) {
    if (object == nullptr) {
      throw std::invalid_argument("HandleTable::insert: null object");
    }
    std::unique_lock lock(mutex_);
    std::uint32_t index = 0;
    if (free_.empty()) {
      index = static_cast<std::uint32_t>(slots_.size());
      slots_.emplace_back();
    } else {
      index = free_.back();
      free_.pop_back();
    }
    Slot& slot = slots_[index];
    slot.object = std::move(object);
    ++live_;
    return make_id(slot.generation, index);
  }

  // Returns the object for id, or null. Either way, state says why.
  std::shared_ptr<T> find(std::uint64_t id, HandleState& state) const {
    std::shared_lock lock(mutex_);
    const Slot* slot = locate(id, state);
    return slot != nullptr ? slot->object : nullptr;
  }

  // Removes the object for id and returns it, or returns null. Either way,
  // state says why. Afterwards id reports kClosed.
  std::shared_ptr<T> remove(std::uint64_t id, HandleState& state) {
    std::unique_lock lock(mutex_);
    Slot* slot = locate(id, state);
    if (slot == nullptr) {
      return nullptr;
    }
    // A slot whose generation would wrap is retired rather than reused, so an
    // id can never become live again.
    const bool reuse = slot->generation < std::numeric_limits<std::uint32_t>::max();
    // Growing the free list is the only step that can throw, so it comes
    // first: if it fails, nothing has changed and the id is still live.
    if (reuse) {
      free_.push_back(index_of(id));
    }
    std::shared_ptr<T> object = std::move(slot->object);  // leaves the slot empty
    if (reuse) {
      ++slot->generation;
    }
    --live_;
    return object;
  }

  // The number of live objects.
  std::size_t size() const {
    std::shared_lock lock(mutex_);
    return live_;
  }

 private:
  static std::uint64_t make_id(std::uint32_t generation, std::uint32_t index) {
    return (std::uint64_t{generation} << 32) | index;
  }
  static std::uint32_t generation_of(std::uint64_t id) {
    return static_cast<std::uint32_t>(id >> 32);
  }
  static std::uint32_t index_of(std::uint64_t id) {
    return static_cast<std::uint32_t>(id & 0xffff'ffffu);
  }

  // Returns the live slot for id, or null. Either way, state says why. One
  // body for const and non-const callers. Caller holds mutex_.
  auto locate(this auto& self, std::uint64_t id, HandleState& state) -> decltype(&self.slots_[0]) {
    const std::uint32_t index = index_of(id);
    const std::uint32_t generation = generation_of(id);
    if (generation == 0 || index >= self.slots_.size()) {
      state = HandleState::kInvalid;
      return nullptr;
    }
    auto& slot = self.slots_[index];
    if (generation == slot.generation && slot.object != nullptr) {
      state = HandleState::kLive;
      return &slot;
    }
    // Generations only grow, so an older one was issued and then removed. A
    // retired slot keeps its last generation with no object.
    state = generation <= slot.generation ? HandleState::kClosed : HandleState::kInvalid;
    return nullptr;
  }
};

}  // namespace tstore::capi

#endif  // TSTORE_CAPI_HANDLE_TABLE_H_
