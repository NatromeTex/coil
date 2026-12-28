// @CoilBootTest: an application's context for the tests of a class. Classes
// that ask for the same one share it (Spring's context cache).
#pragma once

#include <coil/boot/boot.hpp>
#include <coil/test/test.hpp>

namespace coil {
namespace test {

using Settings = std::vector<std::pair<String, String>>;

// @MockBean: replaces the bean `name`, stored as a T.
struct BeanMock {
    String name, type;
    std::function<std::shared_ptr<void>()> make;
};

inline std::vector<std::shared_ptr<MockState>> &bean_mocks() {
    static std::vector<std::shared_ptr<MockState>> all;
    return all;
}
template <class T>
BeanMock mock_bean(const char *name) {
    return {name, rt::class_name_of<T>(), [] {
                auto bean = std::make_shared<Nullable<T>>(T::coil_mock_new());
                bean_mocks().push_back(state_of(*bean, "@MockBean"));
                return std::shared_ptr<void>(bean);
            }};
}
// After each test.
inline void reset_bean_mocks() {
    for (const auto &s : bean_mocks()) {
        std::lock_guard<std::mutex> lk(s->lock);
        s->calls.clear();
        s->stubs.clear();
    }
}

struct Started {
    std::shared_ptr<boot::detail::State> state;
    String error; // it didn't start, and won't
};
inline std::map<String, Started> &contexts() {
    static std::map<String, Started> all;
    return all;
}

template <class App>
boot::detail::State &context(const Settings &settings, const std::vector<String> &args, const std::vector<BeanMock> &mocks) {
    String key = App::coil_qualified;
    for (const auto &p : settings) key += "\n" + p.first + "=" + p.second;
    for (const auto &a : args) key += "\n" + a;
    for (const auto &m : mocks) key += "\n" + m.name + ":" + m.type;
    auto found = contexts().find(key);
    if (found == contexts().end()) {
        Started made;
        try {
            boot::ApplicationContext c = boot::detail::start<App>(args, [&](boot::detail::State &s) {
                s.test_props = settings;
                s.test_props.emplace_back("server.port", "0");
                s.test_props.emplace_back("server.address", "127.0.0.1");
                s.test_props.emplace_back("coil.main.banner-mode", "off");
                for (const auto &m : mocks) s.replaced[m.name] = m.make;
                made.state = s.shared_from_this();
            });
        } catch (const std::exception &e) {
            made.state = nullptr;
            made.error = e.what();
        }
        found = contexts().emplace(key, std::move(made)).first;
    }
    if (!found->second.state) throw Panic("IllegalStateException: Failed to load ApplicationContext: " + found->second.error);
    return *found->second.state;
}

inline void close_contexts() {
    for (auto &c : contexts()) {
        if (c.second.state) boot::ApplicationContext(c.second.state).close();
    }
    contexts().clear();
}

// The test class's object: its dependencies are the context's.
template <class T>
std::unique_ptr<T> create(boot::detail::State &s) {
    boot::Context ctx(s);
    boot::Injector inject(ctx, T::coil_qualified);
    std::unique_ptr<T> t(new T(T::coil_boot_new(inject)));
    t->coil_boot_inject(inject);
    t->coil_boot_init(T::coil_qualified);
    return t;
}

} // namespace test
} // namespace coil
