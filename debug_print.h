#ifdef NDEBUG
#    define DEBUG_PRINT(...)
#else
#    include <iostream>
#    include <set>
#    define DEBUG_PRINT(...) ev3dev::debug::DebugPrint(__VA_ARGS__)
#endif


namespace ev3dev::debug {
    template <typename T> void Print(const T& val) { std::clog << val; }

    template <typename T> void Print(const std::set<T>& set) {
        std::clog << "{";
        for (auto&& v : set) {
            std::clog << v << " ";
        }
        std::clog << "}";
    }

    template <typename... TArgs> void DebugPrint(const TArgs&... args) { (Print(args), ...); }
} // namespace

