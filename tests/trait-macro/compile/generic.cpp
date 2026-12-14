import rstd.core;

struct [[pmacro::attr("rstd::Trait")]] Generic {
    template<typename T>
    void put(T);
};
