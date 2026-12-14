import rstd.core;

struct [[pmacro::attr("rstd::Trait")]] Inferred {
    auto value() const;
};
