/// @file
/// @brief The file ids of one base id.

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <utility>
#include <vector>

/// A small list of file ids. An archive has 800,000 of them, each with one or two ids: those
/// stand in the list itself, only a longer one has memory of its own. 12 bytes.
class FileIdList {
public:
    using value_type = uint32_t;
    using const_iterator = const uint32_t*;

    FileIdList() = default;
    FileIdList(std::initializer_list<uint32_t> ids) : FileIdList(ids.begin(), ids.end()) {}
    template <std::input_iterator It>
    FileIdList(It first, It last) {
        for (; first != last; ++first) push_back(*first);
    }
    FileIdList(const FileIdList& o) : FileIdList(o.begin(), o.end()) {}
    FileIdList(FileIdList&& o) noexcept { swap(o); }
    FileIdList& operator=(FileIdList o) noexcept {
        swap(o);
        return *this;
    }
    ~FileIdList() {
        if (size_ > kInline) delete[] heap();
    }

    size_t size() const { return size_; }
    bool empty() const { return size_ == 0; }
    const uint32_t* data() const { return size_ > kInline ? heap() : ids_; }
    const_iterator begin() const { return data(); }
    const_iterator end() const { return data() + size_; }
    uint32_t operator[](size_t i) const { return data()[i]; }
    uint32_t front() const { return *begin(); }
    uint32_t back() const { return *(end() - 1); }

    void push_back(uint32_t id) {
        if (size_ < kInline) {
            ids_[size_++] = id;
            return;
        }
        // Full at 2, 4, 8...: the next place needs a block of twice the size.
        if ((size_ & (size_ - 1)) == 0) {
            auto more = std::make_unique<uint32_t[]>(size_t{size_} * 2);
            std::memcpy(more.get(), data(), size_t{size_} * sizeof(uint32_t));
            if (size_ > kInline) delete[] heap();
            uint32_t* p = more.release();
            std::memcpy(ids_, &p, sizeof p);
        }
        heap()[size_++] = id;
    }

    /// For what takes the ids as a vector.
    operator std::vector<uint32_t>() const { return {begin(), end()}; }

private:
    static constexpr uint32_t kInline = 2;
    void swap(FileIdList& o) noexcept {
        std::swap(ids_[0], o.ids_[0]);
        std::swap(ids_[1], o.ids_[1]);
        std::swap(size_, o.size_);
    }
    uint32_t* heap() const {
        uint32_t* p = nullptr;
        std::memcpy(&p, ids_, sizeof p);
        return p;
    }

    uint32_t ids_[2] = {};  ///< the ids, or the address of their block when there are more
    uint32_t size_ = 0;
};
static_assert(sizeof(uint32_t*) <= 2 * sizeof(uint32_t) && sizeof(FileIdList) == 12);
