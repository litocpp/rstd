import rstd.core;

struct [[pmacro::derive("rstd::PartialEq", "rstd::Eq")]] Measurement {
    rstd::f64 value;
};
