#if defined(__cpp_exceptions)
[[gnu::noinline]]
void throw_across_units(int& destroyed) {
    struct Guard {
        int& destroyed;
        ~Guard() { ++destroyed; }
    } guard { destroyed };
    throw 42;
}
#endif
