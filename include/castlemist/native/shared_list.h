/// @file
/// @brief A list many readers share: read like a const vector, copied only by who changes it.

#pragma once

#include <cstddef>
#include <initializer_list>
#include <memory>
#include <utility>
#include <vector>

/// The tables of an opened Gw2.dat are such lists (gw2dat.h): every open tool has the same one.
///
/// Reading is safe from any number of threads, also through different SharedLists of the same
/// rows: rows that others can see never change. edit() is the one way to change some, and it
/// makes a copy first unless the rows are this list's alone. One SharedList itself is like any
/// other value: do not assign or edit it while another thread reads that same object.
template <typename T>
class SharedList {
public:
    using value_type = T;
    using const_iterator = typename std::vector<T>::const_iterator;
    using iterator = const_iterator;

    SharedList() = default;
    /// Rows that others may hold too.
    explicit SharedList(std::shared_ptr<const std::vector<T>> rows) : rows_(std::move(rows)) {}
    SharedList& operator=(std::vector<T> rows) {
        rows_ = std::make_shared<std::vector<T>>(std::move(rows));
        own_ = true;
        return *this;
    }
    SharedList& operator=(std::initializer_list<T> rows) { return *this = std::vector<T>(rows); }

    const std::vector<T>& rows() const {
        static const std::vector<T> none;
        return rows_ ? *rows_ : none;
    }
    operator const std::vector<T>&() const { return rows(); }

    size_t size() const { return rows_ ? rows_->size() : 0; }
    bool empty() const { return size() == 0; }
    const T* data() const { return rows().data(); }
    const_iterator begin() const { return rows().begin(); }
    const_iterator end() const { return rows().end(); }
    const T& operator[](size_t i) const { return (*rows_)[i]; }
    const T& at(size_t i) const { return rows().at(i); }
    const T& front() const { return rows().front(); }
    const T& back() const { return rows().back(); }

    /// The rows to change: this list's alone from here on, nobody else sees the change.
    std::vector<T>& edit() {
        if (!own_ || rows_.use_count() != 1) *this = std::vector<T>(rows());
        return const_cast<std::vector<T>&>(*rows_);   // made by operator= above, not const there
    }
    void push_back(T row) { edit().push_back(std::move(row)); }
    void resize(size_t n) { edit().resize(n); }
    void reserve(size_t n) { edit().reserve(n); }

    /// Whether both are one copy in memory.
    bool shares_with(const SharedList& o) const { return rows_ == o.rows_; }

private:
    std::shared_ptr<const std::vector<T>> rows_;
    bool own_ = false;   // made here, so not const and in no loader's hands
};
