module rstd_benches;
import rstd;
import rstd.bench;

using namespace rstd::prelude;

auto rstd_bench::make_suite() -> Result<rstd::bench::Suite, String> {
    rstd::bench::Suite suite;
    auto               added = add_collection_cases(suite);
    if (added.is_err()) return Err(rstd::move(added).unwrap_err());
    return Ok(rstd::move(suite));
}
