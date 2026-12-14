import rstd.core;

struct [[pmacro::attr("rstd::Trait")]] MethodBody {
    auto value() const -> int { return 1; }
};
