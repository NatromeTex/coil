// Monitors: what `synchronized` methods lock, and the methods of components
// that change their own fields. Requests and @Scheduled methods run on several
// threads and share the components.
//
// Components can't depend on each other in a circle, so threads take their
// monitors in the same order and never wait for each other. A connection of
// the database pool is one more thing to wait for: a component that can reach
// the database reserves one first (Resource).
// Included by <coil/runtime.hpp>.
#pragma once

#include <memory>
#include <mutex>

namespace coil {
namespace rt {

// Something a thread reserves before it locks a monitor.
class Resource {
public:
    virtual ~Resource() = default;
    virtual void reserve() = 0;
    virtual void unreserve() noexcept = 0;
};

// A member of an object: each copy of the object has its own.
class Monitor {
public:
    Monitor() = default;
    Monitor(const Monitor &o) : resource(o.resource) {}
    Monitor &operator=(const Monitor &o) {
        resource = o.resource;
        return *this;
    }

    std::shared_ptr<Resource> resource; // set when the component is created

private:
    friend class Locked;
    std::recursive_mutex m_;
};

class Locked {
public:
    explicit Locked(Monitor &m) : m_(m), resource_(m.resource.get()) {
        if (resource_) resource_->reserve();
        m_.m_.lock();
    }
    ~Locked() {
        m_.m_.unlock();
        if (resource_) resource_->unreserve();
    }
    Locked(const Locked &) = delete;
    Locked &operator=(const Locked &) = delete;

private:
    Monitor &m_;
    Resource *resource_;
};

} // namespace rt
} // namespace coil
