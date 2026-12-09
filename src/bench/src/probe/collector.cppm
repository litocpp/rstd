export module rstd.bench:probe.collector;
export import :probe.recorder;

using namespace rstd::prelude;
using rstd::sync::Arc;

export namespace rstd::bench::probe
{

struct ProbeSummary {
    ProbeId        probe;
    usize          count;
    time::Duration inclusive_total;
    time::Duration exclusive_total;
    f64            minimum_ns;
    f64            maximum_ns;
    f64            mean_ns;
    f64            median_ns;
    f64            p95_ns;
    f64            exclusive_mean_ns;
};

struct ThreadProbeSummary {
    thread::ThreadId thread_id;
    ProbeSummary     summary;
};

struct FrameProbeSummary {
    u64          frame;
    ProbeSummary summary;
};

class ProbeReport {
    Arc<ProbeSchema>        schema_;
    Vec<ProbeSummary>       overall_;
    Vec<ThreadProbeSummary> threads_;
    Vec<FrameProbeSummary>  frames_;
    usize                   dropped_samples_;
    Vec<ProbeDiagnostic>    diagnostics_;

public:
    ProbeReport(Arc<ProbeSchema>        schema,
                Vec<ProbeSummary>       overall,
                Vec<ThreadProbeSummary> threads,
                Vec<FrameProbeSummary>  frames,
                usize                   dropped_samples,
                Vec<ProbeDiagnostic>    diagnostics)
        : schema_(rstd::move(schema)),
          overall_(rstd::move(overall)),
          threads_(rstd::move(threads)),
          frames_(rstd::move(frames)),
          dropped_samples_(dropped_samples),
          diagnostics_(rstd::move(diagnostics)) {}

    auto schema() const noexcept -> ref<ProbeSchema> { return schema_.deref(); }
    auto overall() const noexcept -> slice<ProbeSummary> { return overall_.as_slice(); }
    auto by_thread() const noexcept -> slice<ThreadProbeSummary> { return threads_.as_slice(); }
    auto by_frame() const noexcept -> slice<FrameProbeSummary> { return frames_.as_slice(); }
    auto dropped_samples() const noexcept -> usize { return dropped_samples_; }
    auto diagnostics() const noexcept -> slice<ProbeDiagnostic> { return diagnostics_.as_slice(); }
};

class ProbeCollector {
    Arc<ProbeSchema>     schema_;
    Vec<SpanSample>      samples_;
    usize                dropped_samples_ {};
    Vec<ProbeDiagnostic> diagnostics_;

public:
    explicit ProbeCollector(Arc<ProbeSchema> schema)
        : schema_(rstd::move(schema)),
          samples_(Vec<SpanSample>::make()),
          diagnostics_(Vec<ProbeDiagnostic>::make()) {}

    static auto new_(Arc<ProbeSchema> schema) -> ProbeCollector {
        return ProbeCollector(rstd::move(schema));
    }

    auto ingest(const ProbeBatch& batch) -> Result<empty, ProbeError>;

    void record_diagnostic(ProbeDiagnostic diagnostic) {
        diagnostics_.push(rstd::move(diagnostic));
    }

    auto finish() && -> ProbeReport;
};

} // namespace rstd::bench::probe
