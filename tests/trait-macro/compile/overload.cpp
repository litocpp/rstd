import rstd.core;

struct [[pmacro::attr("rstd::Trait")]] Overloaded {
    void put(int);
    void put(float);
};
