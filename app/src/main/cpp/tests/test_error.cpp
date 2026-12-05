// Centralized error handling tests: structured Error, Result<T>, reporting,
// and legacy Status/Expected interop. See docs/CORE_ARCHITECTURE.md §7-§9.

#include "core/error.hpp"
#include "core/event.hpp"
#include "runtime/engine.hpp"
#include "test_framework.hpp"

using namespace burhan;

TEST(error_creation_carries_code_category_and_message) {
    Error error = Error::make(ErrorCode::NotFound, ErrorCategory::Resource, Severity::Error,
                              "asset not found", "assets", "importing 'model.glb'");
    EXPECT_FALSE(error.ok());
    EXPECT_EQ(static_cast<int32_t>(ErrorCode::NotFound), static_cast<int32_t>(error.code));
    EXPECT_EQ(static_cast<int32_t>(ErrorCategory::Resource), static_cast<int32_t>(error.category));
    EXPECT_EQ(static_cast<int32_t>(Severity::Error), static_cast<int32_t>(error.severity));
    EXPECT_STREQ("asset not found", error.message);
    EXPECT_STREQ("assets", error.subsystem);
    EXPECT_STREQ("importing 'model.glb'", error.context);
    EXPECT_TRUE(error.recoverable);
    EXPECT_FALSE(error.isFatal());
    EXPECT_STREQ("NotFound", errorCodeName(ErrorCode::NotFound));
    EXPECT_STREQ("Resource", errorCategoryName(ErrorCategory::Resource));
    EXPECT_STREQ("Error", severityName(Severity::Error));
}

TEST(error_code_validation_accepts_only_defined_codes) {
    EXPECT_TRUE(isValidErrorCode(static_cast<int32_t>(ErrorCode::Ok)));
    EXPECT_TRUE(isValidErrorCode(static_cast<int32_t>(ErrorCode::Internal)));
    EXPECT_FALSE(isValidErrorCode(-1));
    EXPECT_FALSE(isValidErrorCode(999));
    EXPECT_TRUE(isValidErrorCategory(static_cast<int32_t>(ErrorCategory::Reflection)));
    EXPECT_FALSE(isValidErrorCategory(999));
    EXPECT_TRUE(isValidSeverity(static_cast<int32_t>(Severity::Critical)));
    EXPECT_FALSE(isValidSeverity(99));
    // Unknown enum values still render instead of crashing.
    EXPECT_STREQ("Unknown", errorCodeName(static_cast<ErrorCode>(999)));
    EXPECT_STREQ("Unknown", errorCategoryName(static_cast<ErrorCategory>(999)));
    EXPECT_STREQ("Unknown", severityName(static_cast<Severity>(999)));
}

TEST(error_context_and_location_are_preserved_through_propagation) {
    Error base = BURHAN_MAKE_ERROR(ErrorCode::IoError, ErrorCategory::Io, Severity::Error,
                                   "cannot read file", "assets");
    EXPECT_FALSE(base.file.empty());
    EXPECT_TRUE(base.line > 0);
    EXPECT_FALSE(base.function.empty());

    Error withContext = base.withContext("loading scene");
    EXPECT_STREQ("loading scene", withContext.context);
    // Original code/category/message survive propagation.
    EXPECT_EQ(static_cast<int32_t>(ErrorCode::IoError), static_cast<int32_t>(withContext.code));
    EXPECT_STREQ("cannot read file", withContext.message);

    Error withSubsystem = base.withSubsystem("scene");
    // Existing subsystem is kept (first writer wins).
    EXPECT_STREQ("assets", withSubsystem.subsystem);

    Error emptySubsystem = Error::make(ErrorCode::Unknown, ErrorCategory::Generic, Severity::Error, "x");
    EXPECT_STREQ("scene", emptySubsystem.withSubsystem("scene").subsystem);
}

TEST(error_severity_classification_maps_to_log_levels) {
    EXPECT_EQ(static_cast<int>(LogLevel::Trace), static_cast<int>(severityToLogLevel(Severity::Trace)));
    EXPECT_EQ(static_cast<int>(LogLevel::Info), static_cast<int>(severityToLogLevel(Severity::Info)));
    EXPECT_EQ(static_cast<int>(LogLevel::Warn), static_cast<int>(severityToLogLevel(Severity::Warning)));
    EXPECT_EQ(static_cast<int>(LogLevel::Error), static_cast<int>(severityToLogLevel(Severity::Error)));
    EXPECT_EQ(static_cast<int>(LogLevel::Error), static_cast<int>(severityToLogLevel(Severity::Critical)));

    Error warning = Error::make(ErrorCode::Unknown, ErrorCategory::Generic, Severity::Warning, "w");
    EXPECT_FALSE(warning.isFatal());
    EXPECT_TRUE(warning.recoverable);
    Error critical = Error::make(ErrorCode::Internal, ErrorCategory::Fatal, Severity::Critical, "c");
    EXPECT_TRUE(critical.isFatal());
    EXPECT_FALSE(critical.recoverable);
}

TEST(result_success_and_failure_carry_value_or_error) {
    Result<int> good = Result<int>::success(42);
    EXPECT_TRUE(good.ok());
    EXPECT_EQ(42, good.value());
    EXPECT_EQ(42, *good);
    EXPECT_EQ(42, good.valueOr(0));

    Error error = Error::make(ErrorCode::NotFound, ErrorCategory::Resource, Severity::Error, "missing");
    Result<int> bad = Result<int>::failure(error);
    EXPECT_FALSE(bad.ok());
    EXPECT_EQ(static_cast<int32_t>(ErrorCode::NotFound), static_cast<int32_t>(bad.error().code));
    EXPECT_EQ(7, bad.valueOr(7));

    // S5-004: Result<T> is a thin adapter over Expected<T>, not a second result
    // type. The monadic andThen()/map() helpers were removed: they were only
    // used here and they created a competing idiom next to Status/Expected.
    // These assertions pin the adapter contract instead.
    const Expected<int>& legacy = good.asExpected();
    EXPECT_TRUE(legacy.ok());
    EXPECT_EQ(42, legacy.value());
    Expected<int> converted = static_cast<Expected<int>>(good);
    EXPECT_TRUE(converted.ok());
    EXPECT_EQ(42, converted.value());

    const Expected<int>& legacyBad = bad.asExpected();
    EXPECT_FALSE(legacyBad.ok());
    EXPECT_STREQ("missing", legacyBad.error());
    // Round-trip: Expected -> Result -> Expected preserves the outcome.
    EXPECT_TRUE(toResult(legacy).ok());
    EXPECT_EQ(42, toExpected(good).value());
    EXPECT_FALSE(toExpected(bad).ok());
    EXPECT_STREQ("missing", toExpected(bad).error());
    // A legacy Expected carries only a message, so adopting one into a Result
    // yields the default structured code (Unknown/Generic). The richer detail
    // survives only when the Result was built from an Error to begin with.
    EXPECT_EQ(static_cast<int32_t>(ErrorCode::Unknown), static_cast<int32_t>(toResult(legacyBad).error().code));
    EXPECT_EQ(static_cast<int32_t>(ErrorCode::NotFound), static_cast<int32_t>(bad.error().code));
    EXPECT_STREQ("missing", toResult(legacyBad).error().message);
}

TEST(result_void_success_and_failure) {
    Result<void> good = Result<void>::success();
    EXPECT_TRUE(good.ok());
    Error error = Error::make(ErrorCode::InvalidState, ErrorCategory::Lifecycle, Severity::Error, "bad state");
    Result<void> bad = Result<void>::failure(error);
    EXPECT_FALSE(bad.ok());
    EXPECT_STREQ("bad state", bad.error().message);
    // Expected/Status interop for the void case (S5-004).
    EXPECT_FALSE(bad.asStatus().ok);
    EXPECT_TRUE(Result<void>::success().asStatus().ok);
    const Status legacyBad = bad.asStatus();
    EXPECT_FALSE(legacyBad.ok);
    // toStatus flattens the structured error into text, so existing Console
    // surfaces keep showing something useful (message included).
    EXPECT_TRUE(legacyBad.error.find("bad state") != std::string::npos);
    EXPECT_TRUE(legacyBad.error.find("InvalidState") != std::string::npos);
}

TEST(error_reporting_collects_and_flags_critical) {
    CollectingErrorHandler collector;
    ErrorReporter reporter;
    reporter.setHandler(&collector);
    EXPECT_FALSE(reporter.hasCritical());

    reporter.report(Error::make(ErrorCode::NotFound, ErrorCategory::Resource, Severity::Error, "missing"));
    EXPECT_EQ(static_cast<size_t>(1), collector.count());
    EXPECT_FALSE(reporter.hasCritical());

    reporter.reportCritical(Error::make(ErrorCode::Internal, ErrorCategory::Fatal, Severity::Error, "boom"));
    EXPECT_TRUE(reporter.hasCritical());
    EXPECT_TRUE(collector.hasCritical());
    EXPECT_EQ(static_cast<size_t>(1), collector.criticalErrors().size());
    EXPECT_EQ(static_cast<uint64_t>(2), reporter.reportedCount());

    reporter.clearCritical();
    EXPECT_FALSE(reporter.hasCritical());
    // The collected history is kept; only the flag is cleared.
    EXPECT_EQ(static_cast<size_t>(2), collector.count());
    collector.clear();
    EXPECT_EQ(static_cast<size_t>(0), collector.count());
}

TEST(error_reporting_without_handler_still_logs) {
    // No handler attached: report must not crash and must not swallow.
    ErrorReporter reporter;
    reporter.report(Error::make(ErrorCode::Unknown, ErrorCategory::Generic, Severity::Warning, "no handler"));
    EXPECT_EQ(static_cast<uint64_t>(1), reporter.reportedCount());
    EXPECT_FALSE(reporter.hasCritical());
}

TEST(status_interop_round_trips_between_legacy_and_structured) {
    Error structured = Error::make(ErrorCode::ParseError, ErrorCategory::Serialization, Severity::Error,
                                   "bad json", "serializer");
    Status legacy = toStatus(structured);
    EXPECT_FALSE(legacy.ok);
    EXPECT_TRUE(legacy.error.find("ParseError") != std::string::npos);
    EXPECT_TRUE(legacy.error.find("bad json") != std::string::npos);

    Error back = toError(legacy, ErrorCode::ParseError, ErrorCategory::Serialization, "serializer");
    EXPECT_EQ(static_cast<int32_t>(ErrorCode::ParseError), static_cast<int32_t>(back.code));
    EXPECT_STREQ("serializer", back.subsystem);

    Error okBack = toError(Status::success());
    EXPECT_TRUE(okBack.ok());

    Expected<int> legacyGood(5);
    Result<int> structuredGood = toResult(legacyGood);
    EXPECT_TRUE(structuredGood.ok());
    EXPECT_EQ(5, structuredGood.value());

    Expected<int> legacyBad = Expected<int>::failure("nope");
    Result<int> structuredBad = toResult(legacyBad);
    EXPECT_FALSE(structuredBad.ok());

    Expected<int> roundTrip = toExpected(structuredGood);
    EXPECT_TRUE(roundTrip.ok());
    EXPECT_EQ(5, roundTrip.value());
}

TEST(error_to_string_and_json_are_informative_and_safe) {
    Error error = BURHAN_MAKE_ERROR(ErrorCode::ValidationError, ErrorCategory::Validation, Severity::Warning,
                                    "roughness out of range", "scene");
    const std::string text = error.toString();
    EXPECT_TRUE(text.find("ValidationError") != std::string::npos);
    EXPECT_TRUE(text.find("scene") != std::string::npos);
    EXPECT_TRUE(text.find("roughness out of range") != std::string::npos);

    const std::string json = error.toJson();
    EXPECT_TRUE(json.find("\"code\":\"ValidationError\"") != std::string::npos);
    EXPECT_TRUE(json.find("\"subsystem\":\"scene\"") != std::string::npos);
    EXPECT_TRUE(json.find("\"recoverable\":true") != std::string::npos);
    // Ok errors render as Ok, not as an empty object.
    EXPECT_STREQ("Ok", Error::make(ErrorCode::Ok, ErrorCategory::None, Severity::Info, "").toString());
}

TEST(error_engine_initialization_failure_is_critical_and_observable) {
    // A lifecycle failure must reach the centralized reporter, not just a
    // bare Status string, so the lifecycle layer can react to hasCritical().
    Engine engine;
    int initializedEvents = 0;
    engine.eventBus().registerBuiltinEvents();
    Subscription sub = engine.eventBus().subscribeByName("EngineInitialized", [&](const Event&) {
        ++initializedEvents;
        return Status::success();
    });

    EngineConfig config;  // no project filesystem: initialization must fail
    const Status status = engine.initialize(config);
    EXPECT_FALSE(status.ok);
    EXPECT_TRUE(status.error.find("project filesystem") != std::string::npos);
    EXPECT_TRUE(engine.errorReporter().hasCritical());
    EXPECT_TRUE(engine.errorReporter().reportedCount() >= 1);
    // No lifecycle fact is published for a failed initialization.
    EXPECT_EQ(0, initializedEvents);
    // The failure is visible in diagnostics with the severity the caller needs.
    const Json stats = engine.statsJson();
    EXPECT_TRUE(stats["errors"]["hasCritical"].get<bool>());
    engine.shutdown();
}

// S5-004 guard: Result<T> must never be implicitly constructible from an Error,
// or `Result<T> r = someError;` would silently become a success and the failure
// would disappear. Same for the void specialisation. These are compile-time
// assertions, so a regression breaks the build instead of production.
#include <type_traits>
static_assert(!std::is_convertible_v<Error, Result<int>>,
              "Result<T> must not be implicitly constructible from Error (S5-004)");
static_assert(!std::is_convertible_v<Error, Result<void>>,
              "Result<void> must not be implicitly constructible from Error (S5-004)");
static_assert(std::is_constructible_v<Result<int>, Error>,
              "Result<T>::failure(error) must still work (S5-004)");
static_assert(!std::is_convertible_v<Expected<int>, Result<int>>,
              "adopting an Expected must be explicit (S5-004)");
