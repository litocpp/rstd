import rstd.core;

struct [[pmacro::derive("rstd::PartialEq"), pmacro::helper("rstd::PartialEq", skip)]] Item {
    rstd::i32 id;
};
