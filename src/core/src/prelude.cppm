export module rstd.core:prelude;
import :ptr.ptr;
import :ptr.dyn;

import :marker;
import :array;
import :clone;
import :clone_tuple;
import :cmp;
import :ops;
import :convert;

import :option;
import :result;
import :iter;

export namespace rstd::prelude
{

using rstd::mut_ptr;
using rstd::mut_ref;
using rstd::ptr;
using rstd::ref;
using rstd::slice;
using rstd::array;

using rstd::as_cast;

using rstd::as;
using rstd::dyn;
using rstd::Impl;
using rstd::Impled;
using rstd::TraitFuncs;
using rstd::DefaultInClass;
using rstd::DefaultInImpl;

using rstd::Copy;
using rstd::Send;
using rstd::Sized;
using rstd::Sync;
using rstd::clone::Clone;
using rstd::CloneTuple;
using rstd::make_clone_tuple;

using rstd::Fn;
using rstd::FnMut;
using rstd::FnOnce;

using rstd::cmp::Eq;
using rstd::cmp::Ord;
using rstd::cmp::PartialEq;
using rstd::cmp::PartialOrd;
using rstd::convert::AsMut;
using rstd::convert::AsRef;
using rstd::convert::From;
using rstd::convert::Into;
using rstd::convert::TryFrom;
using rstd::convert::TryInto;

using rstd::None;
using rstd::Option;
using rstd::Some;

using rstd::Err;
using rstd::Ok;
using rstd::Result;

using rstd::str;

using rstd::iter::Iterator;
using rstd::iter::IntoIterator;
using rstd::iter::FromIterator;
using rstd::iter::Sum;
using rstd::iter::Product;
using rstd::iter::DoubleEndedIterator;
using rstd::iter::ExactSizeIterator;
using rstd::iter::FusedIterator;
using rstd::iter::TrustedLen;
using rstd::iter::Range;
using rstd::iter::RangeFrom;
using rstd::iter::RangeFull;
using rstd::iter::RangeInclusive;
using rstd::iter::RangeTo;
using rstd::iter::RangeToInclusive;
using rstd::iter::range;
} // namespace rstd::prelude
