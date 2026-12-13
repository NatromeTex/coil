// coil.data's types that Coil code names: Sort, Pageable, PageRequest, Page
// (org.springframework.data.domain) and the repository interfaces. Included
// by <coil/runtime.hpp>. They don't depend on a database: what implements the
// interfaces is in store.hpp.
#pragma once

#include <coil/runtime.hpp>

#include <vector>

namespace coil {
namespace data {

class Sort : public Object {
public:
    struct Order {
        String property;
        bool descending;
    };

    static Nullable<Sort> by(const Nullable<util::List<String>> &properties) {
        Sort s;
        for (const auto &p : properties.get("properties").coil_items()) {
            if (p.is_null() || p.unchecked().empty()) {
                throw Panic("IllegalArgumentException: Property must not be null or empty");
            }
            s.orders_.push_back({p.unchecked(), false});
        }
        return s;
    }
    static Nullable<Sort> unsorted() { return Sort(); }

    Nullable<Sort> ascending() { return directed(false); }
    Nullable<Sort> descending() { return directed(true); }
    Nullable<Sort> and_(const Nullable<Sort> &o) {
        Sort s = *this;
        const Sort &more = o.get("sort");
        s.orders_.insert(s.orders_.end(), more.orders_.begin(), more.orders_.end());
        return s;
    }
    Nullable<Boolean> isSorted() { return !orders_.empty(); }
    Nullable<Boolean> isUnsorted() { return orders_.empty(); }

    const std::vector<Order> &orders() const { return orders_; }

    // "name: ASC,age: DESC"
    String coil_str() const {
        if (orders_.empty()) return "UNSORTED";
        String s;
        for (const Order &o : orders_) s += (s.empty() ? "" : ",") + o.property + (o.descending ? ": DESC" : ": ASC");
        return s;
    }
    bool coil_eq(const Sort &o) const { return coil_str() == o.coil_str(); }
    Int coil_hash() const { return rt::jhash(coil_str()); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<Sort> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    Sort directed(bool descending) const {
        Sort s = *this;
        for (Order &o : s.orders_) o.descending = descending;
        return s;
    }
    std::vector<Order> orders_;
};

// Which page to read. size 0: everything (Pageable.unpaged()).
class Pageable : public Object {
public:
    Pageable() = default;

    static Nullable<Pageable> unpaged() { return Pageable(); }

    Nullable<Boolean> isPaged() { return size_ > 0; }
    Nullable<Boolean> isUnpaged() { return size_ == 0; }
    Nullable<Int> getPageNumber() { return paged().page_; }
    Nullable<Int> getPageSize() { return paged().size_; }
    Nullable<Int> getOffset() { return paged().offset(); }
    Nullable<Sort> getSort() { return sort_; }
    Nullable<Boolean> hasPrevious() { return page_ > 0; }
    Nullable<Pageable> next() { return size_ ? at(page_ + 1) : *this; }
    Nullable<Pageable> previousOrFirst() { return at(page_ > 0 ? page_ - 1 : 0); }
    Nullable<Pageable> first() { return at(0); }

    Int page() const { return page_; }
    Int size() const { return size_; }
    Int offset() const { return rt::imul(page_, size_); }
    const Sort &sort() const { return sort_; }

    String coil_str() const {
        if (!size_) return "INSTANCE"; // what Spring prints
        return "Page request [number: " + rt::str(page_) + ", size " + rt::str(size_) + ", sort: " + sort_.coil_str() + "]";
    }
    bool coil_eq(const Pageable &o) const { return page_ == o.page_ && size_ == o.size_ && sort_.coil_eq(o.sort_); }
    Int coil_hash() const { return rt::jhash(coil_str()); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<Pageable> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

protected:
    Pageable(Int page, Int size, Sort sort) : page_(page), size_(size), sort_(std::move(sort)) {
        if (page < 0) throw Panic("IllegalArgumentException: Page index must not be less than zero");
        if (size < 1) throw Panic("IllegalArgumentException: Page size must not be less than one");
        if (page > std::numeric_limits<Int>::max() / size) throw Panic("IllegalArgumentException: Page index is too large");
    }

private:
    Pageable at(Int page) const { return size_ ? Pageable(page, size_, sort_) : *this; }
    const Pageable &paged() const {
        if (!size_) throw Panic("UnsupportedOperationException");
        return *this;
    }
    Int page_ = 0, size_ = 0;
    Sort sort_;
};

// Adds no data, so that it can be copied into a Pageable.
class PageRequest : public Pageable {
public:
    PageRequest() = default;

    static Nullable<PageRequest> of(const Nullable<Int> &page, const Nullable<Int> &size) {
        return PageRequest(page.get("page"), size.get("size"), Sort());
    }
    static Nullable<PageRequest> of(const Nullable<Int> &page, const Nullable<Int> &size, const Nullable<Sort> &sort) {
        return PageRequest(page.get("page"), size.get("size"), sort.get("sort"));
    }
    static Nullable<PageRequest> ofSize(const Nullable<Int> &size) { return PageRequest(0, size.get("size"), Sort()); }

    Nullable<PageRequest> withPage(const Nullable<Int> &n) { return PageRequest(n.get("page"), size(), sort()); }
    Nullable<PageRequest> withSort(const Nullable<Sort> &s) { return PageRequest(page(), size(), s.get("sort")); }

private:
    PageRequest(Int page, Int size, Sort sort) : Pageable(page, size, std::move(sort)) {}
};

template <class T>
class Page : public Object {
public:
    Page() = default;
    Page(util::List<T> content, Pageable request, Int total)
        : content_(std::move(content)), request_(std::move(request)), total_(total) {}

    Nullable<util::List<T>> getContent() { return content_; }
    Nullable<Int> getTotalElements() { return total_; }
    Nullable<Int> getTotalPages() { return pages(); }
    Nullable<Int> getNumber() { return request_.page(); }
    Nullable<Int> getSize() { return size(); }
    Nullable<Int> getNumberOfElements() { return count(); }
    Nullable<Sort> getSort() { return request_.sort(); }
    Nullable<Pageable> getPageable() { return request_; }
    Nullable<Boolean> hasContent() { return count() > 0; }
    Nullable<Boolean> isEmpty() { return count() == 0; }
    Nullable<Boolean> hasNext() { return more(); }
    Nullable<Boolean> hasPrevious() { return request_.page() > 0; }
    Nullable<Boolean> isFirst() { return request_.page() == 0; }
    Nullable<Boolean> isLast() { return !more(); }
    Nullable<Pageable> nextPageable() { return more() ? request_.next() : Pageable::unpaged(); }
    Nullable<Pageable> previousPageable() { return request_.page() > 0 ? request_.previousOrFirst() : Pageable::unpaged(); }
    void forEach(const Nullable<util::function::Consumer<T>> &action) { content_.forEach(action); }

    template <class U>
    Nullable<Page<U>> map(Nullable<util::function::Function<T, U>> f) {
        util::List<U> out;
        for (const auto &e : content_.coil_items()) out.add(f.get("converter").apply(e));
        return Page<U>(std::move(out), request_, total_);
    }

    String coil_str() const {
        String type = "UNKNOWN";
        if (count() > 0 && !content_.coil_at(0).is_null()) type = rt::class_name_of<T>();
        return "Page " + rt::str(request_.page() + 1) + " of " + rt::str(pages()) + " containing " + type + " instances";
    }
    bool coil_eq(const Page &o) const {
        return total_ == o.total_ && request_.coil_eq(o.request_) && content_.coil_eq(o.content_);
    }
    Int coil_hash() const { return rt::jhash(total_) + 31 * content_.coil_hash(); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<Page> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

    template <class W>
    void coil_json(W &w) {
        w.begin_object();
        w.property("content", content_);
        w.property("totalElements", total_);
        w.property("totalPages", pages());
        w.property("size", size());
        w.property("number", request_.page());
        w.property("numberOfElements", count());
        w.property("first", Boolean(request_.page() == 0));
        w.property("last", Boolean(!more()));
        w.property("empty", Boolean(count() == 0));
        w.end_object();
    }

private:
    Int count() const { return static_cast<Int>(content_.coil_count()); }
    Int size() const { return request_.size() ? request_.size() : count(); }
    Int pages() const { return size() ? total_ / size() + (total_ % size() != 0) : 1; }
    bool more() const { return request_.page() + 1 < pages(); }

    util::List<T> content_;
    Pageable request_;
    Int total_ = 0;
};

// ---- Repositories -------------------------------------------------------------
// Compiler: crud_members and jpa_members in sema.c list the same methods.

template <class T, class ID>
class CrudRepository : public virtual Poly {
public:
    CrudRepository *coil_clone() const override = 0;

    virtual Nullable<T> save(Nullable<T> entity) = 0;
    virtual Nullable<util::List<T>> saveAll(Nullable<util::Iterable<T>> entities) = 0;
    virtual Nullable<util::Optional<T>> findById(Nullable<ID> id) = 0;
    virtual Nullable<Boolean> existsById(Nullable<ID> id) = 0;
    virtual Nullable<util::List<T>> findAll() = 0;
    virtual Nullable<util::List<T>> findAllById(Nullable<util::Iterable<ID>> ids) = 0;
    virtual Nullable<Int> count() = 0;
    virtual void deleteById(Nullable<ID> id) = 0;
    virtual void delete_(Nullable<T> entity) = 0; // "delete" in Coil
    virtual void deleteAllById(Nullable<util::Iterable<ID>> ids) = 0;
    virtual void deleteAll(Nullable<util::Iterable<T>> entities) = 0;
    virtual void deleteAll() = 0;
};

template <class T, class ID>
class JpaRepository : public virtual CrudRepository<T, ID> {
public:
    JpaRepository *coil_clone() const override = 0;

    using CrudRepository<T, ID>::findAll;
    virtual Nullable<util::List<T>> findAll(Nullable<Sort> sort) = 0;
    virtual Nullable<Page<T>> findAll(Nullable<Pageable> pageable) = 0;
};

} // namespace data

template <class T, class ID>
struct is_poly<data::CrudRepository<T, ID>> : std::true_type {};
template <class T, class ID>
struct is_poly<data::JpaRepository<T, ID>> : std::true_type {};

} // namespace coil
