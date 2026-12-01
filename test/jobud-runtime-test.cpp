#include "runtime_priv.hpp"

#include "attempt.hpp"
#include "attempt_repository_priv.hpp"
#include "attribute_codec_priv.hpp"
#include "control_json.hpp"
#include "control_rpc.hpp"
#include "execution_telemetry.hpp"
#include "framing.hpp"
#include "history_json.hpp"
#include "history_rpc.hpp"
#include "history_service.hpp"
#include "http/http_attempt_executor.hpp"
#include "idempotency_codec_priv.hpp"
#include "jobu_version_priv.hpp"
#include "json.hpp"
#include "local_socket.hpp"
#include "management.hpp"
#include "management_json.hpp"
#include "path_diagnostic_priv.hpp"
#include "protocol_priv.hpp"
#include "query.hpp"
#include "retention.hpp"
#include "run_repository_priv.hpp"
#include "secret_json.hpp"
#include "secret_service.hpp"
#include "server.hpp"
#include "sqlite/sqlite_driver.hpp"
#include "sqlite/sqlite_schema.hpp"
#include "statistics_json.hpp"
#include "statistics_rpc.hpp"
#include "statistics_service.hpp"
#include "support/catch_utils.hpp" // IWYU pragma: keep for Catch::StringMaker specializations
#include "support/fake_cron_engine.hpp"
#include "support/fake_event_loop_backend.hpp"
#include "support/fake_http_client.hpp"
#include "support/fake_time_source.hpp"
#include "support/fault_database_driver.hpp"
#include "support/memory_io_device.hpp"
#include "support/operational_log_capture.hpp"
#include "support/recovery_fixture.hpp"
#include "support/storage_fault_helpers.hpp"
#include "transaction.hpp"
#include "utc_timestamp.hpp"
#include "uuid.hpp"
#include "wait_repository_priv.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace jb::jobud::detail {

struct RuntimeTestAccess {
    static auto management(DaemonRuntime& runtime) { return runtime.management(); }

    static auto secrets(DaemonRuntime& runtime) { return runtime.secrets(); }

    static auto statistics(DaemonRuntime& runtime) { return runtime.statistics(); }

    static auto history(DaemonRuntime& runtime) { return runtime.history(); }

    static auto scheduler(DaemonRuntime& runtime) { return runtime.scheduler(); }

    static auto retention(DaemonRuntime& runtime) { return runtime.retention(); }

    static auto telemetry(DaemonRuntime& runtime) { return runtime.telemetry(); }

    static auto rpc(DaemonRuntime& runtime) { return runtime.rpc_server(); }
};

} // namespace jb::jobud::detail

namespace {

using namespace jb::core;
using namespace jb::jobu;
using namespace jb::jobud::detail;
using namespace jb::test;
using namespace std::chrono_literals;
using RunnersResult = Result<RuntimeRunners, Error>;

auto success(AttemptKey key) -> AttemptCompletion
{
    return {.key = key, .outcome = AttemptOutcome::Succeeded, .result = {.data = JsonValue::Object{}}};
}

auto failure() -> Error
{
    return {
        .category = ErrorCategory::Internal,
        .code     = "net.http.backend_failed",
        .message  = "sensitive message",
        .detail   = "sensitive detail",
    };
}

struct ExecutionRecord {
    std::vector<AttemptStartRequest>      starts;
    std::vector<AttemptCompletionHandler> completions;
    std::vector<std::string>              destruction;
    std::function<void()>                 on_start;
    std::function<void()>                 on_destroy;
    bool                                  reject_start{false};
};

/// Probes retained completions during final drains and child teardown while the group and runtime still exist.
class ObservedExecutor final : public AttemptExecutor {
public:
    explicit ObservedExecutor(ExecutionRecord& record)
        : _record{record}
    {}

    ~ObservedExecutor() override
    {
        _record.destruction.emplace_back("executor");
        if (_record.on_destroy) {
            _record.on_destroy();
        }
        if (!_record.completions.empty()) {
            _record.completions.front()(success(_record.starts.front().key));
        }
    }

    auto is_available(JobType type) const noexcept -> bool override { return type == JobType::Cli; }

    auto start(AttemptStartRequest request, AttemptCompletionHandler completion) -> Result<void, Error> override
    {
        _record.starts.push_back(std::move(request));
        if (_record.reject_start) {
            return Result<void, Error>::failure({.category = ErrorCategory::Unavailable,
                                                 .code     = "jobu.executor.rejected",
                                                 .message  = "stage942-private-rejection"});
        }
        _record.completions.push_back(std::move(completion));
        if (_record.on_start) {
            _record.on_start();
        }
        return Result<void, Error>::success();
    }

    auto cancel(AttemptKey const& /*key*/) -> Result<void, Error> override { return Result<void, Error>::success(); }

private:
    ExecutionRecord& _record;
};

struct RuntimeFixture {
    RuntimeFixture()
        : storage{[this](std::unique_ptr<jb::db::Driver> driver) {
            return std::make_unique<FaultDatabaseDriver>(std::move(driver), faults);
        }}
    {
        faults->classify = [this](std::string_view sql) -> std::string {
            if (sql.starts_with("SELECT state AS inventory_state")) {
                if (sql.find("FROM jobu_queues") != std::string_view::npos) {
                    return "inventory.queues";
                }
                if (sql.find("FROM jobu_jobs") != std::string_view::npos) {
                    return "inventory.jobs";
                }
                return "inventory.runs";
            }
            if (sql.starts_with("SELECT value_blob FROM jobu_secrets")) {
                return "dispatch.secret";
            }
            if (sql.starts_with("SELECT id FROM jobu_runs WHERE 1 = 1") &&
                sql.find("AND state = :state") == std::string_view::npos) {
                auto committed = std::ranges::find(faults->calls,
                                                   DatabaseCall{
                                                       .boundary  = "connection",
                                                       .operation = DatabaseOperation::Commit,
                                                       .phase     = DatabaseFaultPhase::AfterSuccess,
                                                   });
                return committed == faults->calls.end() ? "recovery.scan" : "recovery.final_scan";
            }
            if (sql.starts_with("INSERT INTO jobu_attempt_output")) {
                return "recovery.output";
            }
            if (sql.starts_with("SELECT id AS run_id, type AS run_type, payload_json AS run_payload_json")) {
                return "secrets.snapshots";
            }
            if (sql.starts_with("INSERT INTO jobu_secret_refs")) {
                return "management.references";
            }
            if (sql.starts_with("INSERT INTO jobu_secrets")) {
                return "secrets.insert";
            }
            if (sql.starts_with("INSERT INTO jobu_queues")) {
                return "management.queue";
            }
            if (sql.starts_with("UPDATE jobu_runs SET state = 'cancelled'")) {
                return "cancellation.run";
            }
            return "other";
        };
        time.set_utc(UtcTimePoint{120s});
        auto queue              = recovery_queue(recovery_id(1));
        queue.concurrency_limit = 2;
        storage.insert_queue(queue);
        options.socket_path      = storage.directory.path() / "daemon.sock";
        options.cli_concurrency  = 1;
        options.http_concurrency = 1;
    }

    auto seed(std::uint32_t suffix = 1, JobType type = JobType::Cli, RunState state = RunState::Scheduled)
        -> RecoveryRunFixture
    {
        auto job = storage.make_job(recovery_id(suffix + 10), recovery_id(1), type);
        if (state == RunState::Succeeded) {
            // Startup requires a finished one-time definition when its final run has completed.
            job.state = JobState::Succeeded;
        }
        auto run = storage.make_run(recovery_id(suffix + 100), job, state);
        storage.insert_job(job);
        storage.insert_run(run);
        return run;
    }

    void create_runtime(std::function<bool()> should_stop = {}, CronEngine const* cron_override = nullptr)
    {
        runtime = std::make_unique<DaemonRuntime>(*loop.loop,
                                                  storage.database,
                                                  storage.registry,
                                                  cron_override ? *cron_override : cron,
                                                  generator,
                                                  time,
                                                  options,
                                                  std::move(should_stop));
    }

    auto make_runners() -> RunnersResult
    {
        ++factory_calls;
        CHECK(runtime->state() == RuntimeState::Recovering);
        CHECK_FALSE(std::filesystem::exists(options.socket_path));
        auto client = std::make_unique<FakeHttpClient>();
        http        = client.get();
        client->destroyed.connect(runtime.get(), [this] { record.destruction.emplace_back("http"); });
        auto group = std::make_unique<AttemptExecutorGroup>();
        REQUIRE(group->add(JobType::Cli, std::make_unique<ObservedExecutor>(record)));
        REQUIRE(group->add(JobType::Http, std::make_unique<http::HttpAttemptExecutor>(*client, time)));
        return RunnersResult::success({.http = std::move(client), .executors = std::move(group)});
    }

    auto run(std::function<int()> const& execute) -> int
    {
        return runtime->run([this] { return make_runners(); }, execute);
    }

    void require_running(RecoveryRunFixture const& expected)
    {
        detail::RunRepository runs{storage.database, storage.registry};
        auto                  run = runs.find_by_id(expected.run.id);
        REQUIRE(run);
        REQUIRE(run->has_value());
        REQUIRE(run->value().state == RunState::Running);
        detail::AttemptRepository attempts{storage.database};
        auto                      attempt = attempts.find(expected.run.id, 1);
        REQUIRE(attempt);
        REQUIRE(attempt->has_value());
        REQUIRE(attempt->value().state == AttemptState::Running);
        auto output = attempts.find_output(expected.run.id, 1);
        REQUIRE(output);
        REQUIRE_FALSE(output->has_value());
    }

    jb::core::priv::FakeEventLoop          loop{jb::core::priv::make_fake_event_loop()};
    jb::core::priv::ScopedCurrentEventLoop current{loop.loop.get()};
    std::shared_ptr<DatabaseFaultState>    faults = std::make_shared<DatabaseFaultState>();
    RecoveryFixture                        storage;
    FakeTimeSource                         time;
    FakeCronEngine                         cron;
    UuidV7Generator                        generator{time};
    StartupOptions                         options;
    ExecutionRecord                        record;
    FakeHttpClient*                        http{};
    int                                    factory_calls{};
    std::unique_ptr<DaemonRuntime>         runtime;
};

auto request(std::string_view method, std::string_view name) -> std::string
{
    auto json = jb::rpc::detail::encode_request(
        1,
        method,
        JsonValue{.data = JsonValue::Object{{"name", JsonValue{.data = std::string{name}}}}});
    auto serialized = serialize_json(json);
    REQUIRE(serialized);
    auto frame = jb::rpc::frame_message(*serialized);
    REQUIRE(frame);
    return std::move(*frame);
}

auto execution_records(OperationalLogCapture const& capture) -> std::vector<OperationalRecord>
{
    auto records = capture.records();
    std::erase_if(records, [](auto const& record) {
        return !record.event.starts_with("jobud.attempt.") && record.event != "jobud.run.retry_scheduled" &&
               record.event != "jobud.run.succeeded" && record.event != "jobud.run.failed" &&
               record.event != "jobud.run.cancelled";
    });
    return records;
}

class RuntimeRpcEndpoint {
public:
    explicit RuntimeRpcEndpoint(jb::rpc::Server& server)
    {
        auto device = std::make_unique<MemoryIODevice>();
        _device     = device.get();
        device->open();
        REQUIRE(server.add_connection(std::move(device)));
    }

    auto call(std::string_view method, JsonValue params) -> jb::rpc::detail::ResponseEnvelope
    {
        auto document = jb::rpc::detail::encode_request(_next_id++, method, params);
        auto body     = serialize_json(document);
        REQUIRE(body);
        auto framed = jb::rpc::frame_message(*body);
        REQUIRE(framed);
        _device->inject_input(*framed);

        jb::rpc::StreamFramer framer;
        auto                  bodies = framer.append(_device->take_written_data());
        REQUIRE(bodies);
        REQUIRE(bodies->size() == 1);
        auto parsed = parse_json(bodies->front());
        REQUIRE(parsed);
        auto decoded = jb::rpc::detail::decode_response_document(*parsed);
        REQUIRE(decoded);
        REQUIRE(decoded->entries.size() == 1);
        return std::move(decoded->entries.front());
    }

private:
    MemoryIODevice* _device{};
    std::uint64_t   _next_id{1};
};

auto rpc_result(jb::rpc::detail::ResponseEnvelope const& response) -> JsonValue const&
{
    REQUIRE(std::holds_alternative<JsonValue>(response.payload));
    return std::get<JsonValue>(response.payload);
}

// Compare exact stored documents rather than projected replies, so public reads cannot conceal a rewrite.
auto legacy_documents(jb::db::Database& database) -> std::vector<std::string>
{
    jb::db::Query query{database};
    REQUIRE(query.prepare("SELECT attributes_json AS document FROM jobu_jobs "
                          "UNION ALL SELECT attributes_json FROM jobu_runs "
                          "UNION ALL SELECT request_json FROM jobu_idempotency "
                          "UNION ALL SELECT result_json FROM jobu_idempotency ORDER BY document"));
    REQUIRE(query.exec());
    auto documents = std::vector<std::string>{};
    while (true) {
        auto next = query.next();
        REQUIRE(next);
        if (!*next) {
            break;
        }
        auto const* value = query.value("document");
        REQUIRE(value != nullptr);
        documents.push_back(std::get<std::string>(*value));
    }
    return documents;
}

void check_runner_view(JsonValue const& result, AttributeRegistry const& registry, JobType type)
{
    auto const& attributes = result.as_object().at("attributes").as_object();
    REQUIRE(attributes.size() == (type == JobType::Cli ? 13U : 17U));
    for (auto const& definition : registry.definitions()) {
        CHECK(attributes.contains(definition.name) == attribute_applies_to(definition, type));
    }
    CHECK(attributes.at("job.timeout").as_uint() == 42000U);
}

auto rpc_error(jb::rpc::detail::ResponseEnvelope const& response) -> jb::rpc::RpcError const&
{
    REQUIRE(std::holds_alternative<jb::rpc::RpcError>(response.payload));
    return std::get<jb::rpc::RpcError>(response.payload);
}

void check_application_error(jb::rpc::detail::ResponseEnvelope const& response,
                             std::string_view                         category,
                             std::string_view                         code)
{
    auto const& error = rpc_error(response);
    CHECK(error.code == static_cast<std::int64_t>(jb::rpc::ErrorCode::ApplicationError));
    REQUIRE(error.data);
    REQUIRE(error.data->is_object());
    auto const& data = error.data->as_object();
    REQUIRE(data.size() == 2);
    CHECK(data.at("category").as_string() == category);
    CHECK(data.at("code").as_string() == code);
    CHECK(error.message.find("private-backend-marker") == std::string::npos);
}

} // namespace

TEST_CASE("Daemon recovery failure prevents runner construction listening and dispatch")
{
    RuntimeFixture fixture;
    fixture.seed(1, JobType::Cli, RunState::Running);
    {
        jb::db::Query query{fixture.storage.database};
        REQUIRE(query.exec("DELETE FROM jobu_attempts"));
    }
    fixture.create_runtime();
    auto result = fixture.run([] {
        FAIL("must not enter event loop");
        return EXIT_SUCCESS;
    });
    REQUIRE(result == EXIT_FAILURE);
    REQUIRE(fixture.factory_calls == 0);
    REQUIRE(fixture.record.starts.empty());
    REQUIRE_FALSE(std::filesystem::exists(fixture.options.socket_path));
    REQUIRE(fixture.runtime->state() == RuntimeState::Stopped);
}

TEST_CASE("Daemon injected recovery failures never construct runners or enter serving")
{
    using Operation = DatabaseOperation;
    using Phase     = DatabaseFaultPhase;
    for (auto const& fault : std::vector<DatabaseCall>{
             {.boundary = "recovery.scan", .operation = Operation::Prepare},
             {.boundary = "recovery.output", .operation = Operation::Execute},
             {.boundary = "connection", .operation = Operation::Commit},
             {.boundary = "connection", .operation = Operation::Commit, .phase = Phase::AfterSuccess},
             {.boundary = "recovery.final_scan", .operation = Operation::Fetch},
    }) {
        DYNAMIC_SECTION(fault.boundary << ' ' << static_cast<int>(fault.operation) << ' '
                                       << static_cast<int>(fault.phase))
        {
            RuntimeFixture fixture;
            auto           original = fixture.seed(1, JobType::Cli, RunState::Running);
            fixture.create_runtime();
            fixture.faults->calls.clear();
            fixture.faults->faults.push_back({.at = fault, .error = fault_error()});
            auto result = fixture.run([] {
                FAIL("failed recovery must not enter the event loop");
                return EXIT_SUCCESS;
            });
            CHECK(result == EXIT_FAILURE);
            require_consumed_faults(*fixture.faults);
            CHECK(fixture.factory_calls == 0);
            CHECK(fixture.record.starts.empty());
            CHECK_FALSE(std::filesystem::exists(fixture.options.socket_path));
            CHECK(fixture.runtime->state() == RuntimeState::Stopped);

            fixture.runtime.reset();
            fixture.storage.reopen();
            if (fault.phase == Phase::AfterSuccess || fault.boundary == "recovery.final_scan") {
                detail::RunRepository runs{fixture.storage.database, fixture.storage.registry};
                auto                  repaired = runs.find_by_id(original.run.id);
                REQUIRE(repaired);
                REQUIRE(*repaired);
                CHECK((*repaired)->state == RunState::Interrupted);
            }
            else {
                fixture.storage.require_run(original);
            }
        }
    }
}

TEST_CASE("Daemon recovery precedes runner construction and scheduler startup")
{
    OperationalLogGuard logs;
    RuntimeFixture      fixture;
    auto                interrupted = fixture.seed(1, JobType::Cli, RunState::Running);
    auto                runnable    = fixture.seed(2);
    fixture.create_runtime();
    fixture.record.on_start = [&] {
        auto records = logs.capture->records();
        REQUIRE(records.size() == 2);
        CHECK(records[0].event == "jobud.recovery.completed");
        CHECK(records[1].event == "jobud.inventory.loaded");
        CHECK(records[1].fields.at("jobs_active").as_uint() == 1);
        CHECK(records[1].fields.at("runs_scheduled").as_uint() == 1);
    };
    auto result = fixture.runtime->run(
        [&] {
            auto records = logs.capture->records();
            REQUIRE(records.size() == 2);
            CHECK(records.back().event == "jobud.inventory.loaded");
            // Reading and beginning another transaction here proves snapshot queries and ownership have unwound.
            auto transaction = jb::db::Transaction::begin(fixture.storage.database);
            REQUIRE(transaction);
            REQUIRE(transaction->rollback());
            return fixture.make_runners();
        },
        [&] {
            REQUIRE(fixture.runtime->state() == RuntimeState::Serving);
            REQUIRE(std::filesystem::is_socket(fixture.options.socket_path));
            REQUIRE(fixture.record.starts.size() == 1);
            REQUIRE(fixture.record.starts.front().key.run_id == runnable.run.id);
            detail::RunRepository runs{fixture.storage.database, fixture.storage.registry};
            auto                  run = runs.find_by_id(interrupted.run.id);
            REQUIRE(run);
            REQUIRE(run->has_value());
            REQUIRE(run->value().state == RunState::Interrupted);
            fixture.runtime->request_stop();
            return EXIT_SUCCESS;
        });
    REQUIRE(result == EXIT_SUCCESS);
    REQUIRE(fixture.record.destruction == std::vector<std::string>{"executor", "http"});
    fixture.require_running(runnable);
    REQUIRE_FALSE(std::filesystem::exists(fixture.options.socket_path));
}

TEST_CASE("Daemon inventory failures stop startup before runner construction", "[jobud][inventory][fault]")
{
    auto const          operation   = GENERATE(DatabaseOperation::Prepare,
                                               DatabaseOperation::Execute,
                                               DatabaseOperation::Fetch,
                                               DatabaseOperation::Finish,
                                               DatabaseOperation::Commit);
    auto const          phase       = GENERATE(DatabaseFaultPhase::Before, DatabaseFaultPhase::AfterSuccess);
    auto const          signal_stop = GENERATE(false, true);
    OperationalLogGuard logs;
    RuntimeFixture      fixture;
    fixture.seed();
    auto const before       = storage_snapshot(fixture.storage.database);
    bool       armed        = false;
    bool       stop         = false;
    fixture.faults->observe = [&](DatabaseCall const& call) {
        // Arm only once inventory has started; a connection commit fault must never target recovery.
        if (!armed && call == DatabaseCall{.boundary = "inventory.queues", .operation = DatabaseOperation::Prepare}) {
            armed = true;
            stop  = signal_stop;
            fixture.faults->faults.push_back({
                .at    = {.boundary  = operation == DatabaseOperation::Commit ? "connection" : "inventory.jobs",
                          .operation = operation,
                          .phase     = phase},
                .error = fault_error()
            });
        }
    };
    fixture.create_runtime([&] { return stop; });
    CHECK(fixture.run([] {
        FAIL("inventory failure cannot serve");
        return EXIT_SUCCESS;
    }) == EXIT_FAILURE);
    REQUIRE(armed);
    require_consumed_faults(*fixture.faults);
    CHECK(fixture.factory_calls == 0);
    CHECK(fixture.record.starts.empty());
    CHECK_FALSE(std::filesystem::exists(fixture.options.socket_path));
    auto const records = logs.capture->records();
    CHECK(std::ranges::none_of(records, [](auto const& record) {
        return record.event == "jobud.inventory.loaded" || record.event == "jobud.ready";
    }));
    REQUIRE(records.back().event == "jobud.failed");
    CHECK(records.back().fields.at("subsystem").as_string() == "inventory");
    CHECK(records.back().fields.at("code").as_string() == "db.io");
    for (auto const& record : records) {
        CHECK(record.message.find("private-backend-marker") == std::string::npos);
        auto fields = serialize_json({.data = record.fields});
        REQUIRE(fields);
        CHECK(fields->find("private-backend-marker") == std::string::npos);
    }
    fixture.storage.reopen(); // Commit acknowledgement failures may poison the old connection during cleanup.
    CHECK(storage_snapshot(fixture.storage.database) == before);
}

TEST_CASE("Daemon cancelled startup never announces successful inventory", "[jobud][inventory][signal]")
{
    std::string_view const boundary = GENERATE("before", "during", "after");
    OperationalLogGuard    logs;
    RuntimeFixture         fixture;
    bool                   stop               = false;
    bool                   snapshot_started   = false;
    bool                   snapshot_committed = false;
    fixture.faults->observe                   = [&](DatabaseCall const& call) {
        if (call == DatabaseCall{.boundary = "inventory.queues", .operation = DatabaseOperation::Prepare}) {
            snapshot_started = true;
            stop             = std::string_view{boundary} == "during";
        }
        if (snapshot_started && call == DatabaseCall{.boundary  = "connection",
                                                     .operation = DatabaseOperation::Commit,
                                                     .phase     = DatabaseFaultPhase::AfterSuccess}) {
            snapshot_committed = true;
            stop               = true;
        }
    };
    fixture.create_runtime([&] {
        auto const records = logs.capture->records();
        bool       recovered =
            std::ranges::any_of(records, [](auto const& record) { return record.event == "jobud.recovery.completed"; });
        return stop || (std::string_view{boundary} == "before" && recovered);
    });
    CHECK(fixture.run([] {
        FAIL("cancelled inventory startup cannot serve");
        return EXIT_FAILURE;
    }) == EXIT_SUCCESS);
    CHECK(snapshot_started == (std::string_view{boundary} != "before"));
    CHECK(snapshot_committed == snapshot_started);
    CHECK(fixture.factory_calls == 0);
    auto const records = logs.capture->records();
    CHECK(std::ranges::none_of(records, [](auto const& record) {
        return record.event == "jobud.inventory.loaded" || record.event == "jobud.ready" ||
               record.event == "jobud.failed";
    }));
}

TEST_CASE("Daemon recovery failure cannot emit inventory", "[jobud][inventory][recovery][fault]")
{
    OperationalLogGuard logs;
    RuntimeFixture      fixture;
    fixture.faults->calls.clear();
    fixture.faults->faults.push_back({
        .at    = {.boundary = "recovery.scan", .operation = DatabaseOperation::Execute},
        .error = fault_error()
    });
    fixture.create_runtime();
    CHECK(fixture.run([] {
        FAIL("failed recovery cannot serve");
        return EXIT_SUCCESS;
    }) == EXIT_FAILURE);
    require_consumed_faults(*fixture.faults);
    CHECK(fixture.factory_calls == 0);
    auto const records = logs.capture->records();
    REQUIRE(records.size() == 1);
    CHECK(records.front().event == "jobud.failed");
    CHECK(records.front().fields.at("subsystem").as_string() == "recovery");
}

TEST_CASE("Daemon activates configured checkpoints before dispatch and creates complete new work", "[jobud][telemetry]")
{
    auto           interval = GENERATE(1s, 37s);
    RuntimeFixture f;
    auto           running                  = f.seed(1);
    auto           waiting                  = f.seed(2);
    f.options.telemetry_checkpoint_interval = interval;
    f.create_runtime();
    REQUIRE(f.run([&] {
        detail::WaitRepository timing{f.storage.database};
        REQUIRE(timing.read(waiting.run.id)->open_epoch);
        CHECK(timing.read(waiting.run.id)->quality == detail::WaitQuality::Partial);
        CHECK_FALSE(timing.read(running.run.id)->open_epoch);

        auto* management = RuntimeTestAccess::management(*f.runtime);
        auto  created    = management->create_job({
            .queue    = recovery_id(1),
            .schedule = OnceSchedule{.planned_at = f.time.utc_now() + 1h},
            .payload  = JsonValue{.data = JsonValue::Object{{"command", JsonValue{.data = std::string{"/true"}}}}},
        });
        REQUIRE(created);
        detail::RunRepository runs{f.storage.database, f.storage.registry};
        auto                  future = runs.find_schedule_owned(created->id);
        REQUIRE(future);
        REQUIRE(future->has_value());
        CHECK(timing.read((**future).id)->quality == detail::WaitQuality::Complete);
        CHECK_FALSE(timing.read((**future).id)->open_epoch);

        // Isolate checkpoint cadence from scheduler wakes and the independently active retention timer.
        RuntimeTestAccess::retention(*f.runtime)->stop();
        RuntimeTestAccess::scheduler(*f.runtime)->shutdown();
        REQUIRE(jb::core::priv::EventLoopTestAccess::active_timer_count(*f.loop.loop) == 1);
        for (int page = 1; page <= 2; ++page) {
            f.time.advance(interval);
            auto before = Clock::now();
            jb::core::priv::EventLoopTestAccess::fire_next_timer(*f.loop.loop);
            auto after = Clock::now();
            CHECK(timing.read(waiting.run.id)->runnable_wait_us ==
                  std::chrono::duration_cast<std::chrono::microseconds>(page * interval).count());
            auto deadline = jb::core::priv::EventLoopTestAccess::next_timer_deadline(*f.loop.loop);
            REQUIRE(deadline);
            CHECK(*deadline >= before + interval);
            CHECK(*deadline <= after + interval);
        }
        f.faults->calls.clear();
        f.runtime->request_stop();
        CHECK(f.faults->calls.empty());
        return EXIT_SUCCESS;
    }) == EXIT_SUCCESS);
    detail::WaitRepository timing{f.storage.database};
    CHECK_FALSE(timing.read(waiting.run.id)->open_epoch);
    f.require_running(running);
    CHECK(jb::core::priv::EventLoopTestAccess::active_timer_count(*f.loop.loop) == 0);
}

TEST_CASE("Daemon recovery successors are covered before telemetry activation", "[jobud][telemetry][recovery]")
{
    RuntimeFixture f;
    auto           job = f.storage.make_job(recovery_id(11), recovery_id(1));
    job.schedule       = CronSchedule{.expression = "* * * * *", .timezone = "UTC"};
    f.cron.set_occurrences(std::get<CronSchedule>(job.schedule), {UtcTimePoint{180s}, UtcTimePoint{240s}});
    f.storage.insert_job(job); // Recovery must create the missing recurring occurrence.
    f.create_runtime();
    REQUIRE(f.run([&] {
        detail::RunRepository runs{f.storage.database, f.storage.registry};
        auto                  successor = runs.find_schedule_owned(job.id);
        REQUIRE(successor);
        REQUIRE(successor->has_value());
        detail::WaitRepository timing{f.storage.database};
        auto                   row = timing.read((**successor).id);
        REQUIRE(row);
        CHECK(row->quality == detail::WaitQuality::Complete);
        CHECK(row->runnable_wait_us == 0);
        CHECK_FALSE(row->open_epoch);
        f.runtime->request_stop();
        return EXIT_SUCCESS;
    }) == EXIT_SUCCESS);
}

TEST_CASE("Daemon settles captured timing after a synchronous mutation receiver unwinds", "[jobud][telemetry][stop]")
{
    RuntimeFixture f;
    auto           running = f.seed(1);
    auto           waiting = f.seed(2);
    f.create_runtime();
    bool stopped = false;
    auto result  = f.run([&] {
        auto* telemetry = RuntimeTestAccess::telemetry(*f.runtime);
        REQUIRE(telemetry != nullptr);
        RuntimeTestAccess::scheduler(*f.runtime)->request_rescan();
        jb::core::priv::EventLoopTestAccess::fire_next_timer(*f.loop.loop);
        detail::WaitRepository timing{f.storage.database};
        REQUIRE(timing.read(waiting.run.id)->open_epoch);
        f.time.advance(5s);
        auto* management = RuntimeTestAccess::management(*f.runtime);
        auto  connection = management->mutation_committed.connect(f.runtime.get(), [&] {
            auto calls = f.faults->calls;
            f.runtime->request_stop();
            CHECK(f.faults->calls == calls);
            CHECK(f.record.destruction.empty());
            CHECK(timing.read(waiting.run.id)->runnable_wait_us == 0);
            REQUIRE_FALSE(management->create_queue({.name = "late"}));
            stopped = true;
        });
        REQUIRE(management->create_queue({.name = "stop-trigger"}));
        connection.disconnect();
        REQUIRE(stopped);
        f.time.advance(100h);
        return EXIT_SUCCESS;
    });
    REQUIRE(result == EXIT_SUCCESS);
    detail::WaitRepository timing{f.storage.database};
    auto                   row = timing.read(waiting.run.id);
    REQUIRE(row);
    CHECK(row->runnable_wait_us == 5'000'000);
    CHECK(row->quality == detail::WaitQuality::Partial);
    CHECK_FALSE(row->open_epoch);
    f.require_running(running);
    CHECK(f.record.destruction == std::vector<std::string>{"executor", "http"});
    CHECK(jb::core::priv::EventLoopTestAccess::active_timer_count(*f.loop.loop) == 0);
}

TEST_CASE("Daemon skips healthy timing writes after fatal stop including late runner failure",
          "[jobud][telemetry][fault]")
{
    auto           mode = GENERATE(0, 1, 2);
    RuntimeFixture f;
    f.seed(1);
    auto waiting = f.seed(2);
    f.create_runtime();
    auto result = f.run([&] {
        auto* telemetry = RuntimeTestAccess::telemetry(*f.runtime);
        REQUIRE(telemetry != nullptr);
        RuntimeTestAccess::scheduler(*f.runtime)->request_rescan();
        jb::core::priv::EventLoopTestAccess::fire_next_timer(*f.loop.loop);
        detail::WaitRepository timing{f.storage.database};
        REQUIRE(timing.read(waiting.run.id)->open_epoch);
        f.time.advance(5s);
        f.runtime->request_stop();
        if (mode == 1) {
            // Shutdown of the CLI executor reveals a shared HTTP failure after the stop
            // boundary was captured, but before runtime decides whether cleanup may write.
            f.record.on_destroy = [&] { REQUIRE(f.http->inject_shared_failure(failure())); };
        }
        else {
            if (mode == 2) {
                auto transaction = jb::db::Transaction::begin(f.storage.database);
                REQUIRE(transaction);
                f.faults->faults.push_back({
                    .at    = {.boundary = "connection", .operation = DatabaseOperation::Rollback},
                    .error = fault_error("db.rollback_failed"),
                });
                REQUIRE_FALSE(transaction->rollback());
            }
            f.runtime->fail("test", failure());
        }
        f.faults->calls.clear();
        return EXIT_SUCCESS;
    });
    REQUIRE(result == EXIT_FAILURE);
    CHECK(f.faults->calls.empty());
    if (mode == 2) {
        f.storage.reopen();
    }
    detail::WaitRepository timing{f.storage.database};
    auto                   row = timing.read(waiting.run.id);
    REQUIRE(row);
    CHECK(row->open_epoch);
    CHECK(row->runnable_wait_us == 0);
    CHECK(jb::core::priv::EventLoopTestAccess::active_timer_count(*f.loop.loop) == 0);
}

TEST_CASE("Daemon telemetry failure gates admission before the notifying receiver returns", "[jobud][telemetry][fault]")
{
    RuntimeFixture f;
    f.create_runtime();
    bool notified = false;
    auto result   = f.run([&] {
        auto* telemetry = RuntimeTestAccess::telemetry(*f.runtime);
        REQUIRE(telemetry != nullptr);
        telemetry->failed.connect(f.runtime.get(), [&](Error const&) {
            CHECK(f.runtime->exit_code() == EXIT_FAILURE);
            CHECK(f.runtime->state() == RuntimeState::Stopping);
            CHECK(f.record.destruction.empty());
            auto calls = f.faults->calls;
            REQUIRE_FALSE(RuntimeTestAccess::management(*f.runtime)->create_queue({.name = "late"}));
            CHECK(f.faults->calls == calls);
            f.storage.reopen();
            notified = true;
        });
        RuntimeTestAccess::retention(*f.runtime)->stop();
        f.faults->faults.push_back({
            .at    = {.boundary = "connection", .operation = DatabaseOperation::Begin},
            .error = fault_error(),
        });
        jb::core::priv::EventLoopTestAccess::fire_next_timer(*f.loop.loop);
        REQUIRE(notified);
        return EXIT_SUCCESS;
    });
    REQUIRE(result == EXIT_FAILURE);
    require_consumed_faults(*f.faults);
}

TEST_CASE("Daemon activates configured retention with inherited finite and unlimited policies", "[jobud][retention]")
{
    auto                inherited_retention = GENERATE(0s, 5s);
    auto const          level               = GENERATE(LogLevel::Info, LogLevel::Debug1, LogLevel::Debug2);
    OperationalLogGuard logs;
    logs.capture->set_level(level);
    RuntimeFixture f;
    auto           inherited                = f.seed(1, JobType::Cli, RunState::Succeeded);
    f.options.default_retention             = inherited_retention;
    f.options.history_batch_size            = 1;
    f.options.history_sweep_interval        = 37s;
    f.options.telemetry_checkpoint_interval = 86400s;

    std::vector<RecoveryRunFixture> overrides;
    for (auto suffix : {2U, 3U}) {
        auto queue              = recovery_queue(recovery_id(suffix));
        queue.history_retention = suffix == 2U ? 0s : 5s;
        f.storage.insert_queue(queue);
        auto job  = f.storage.make_job(recovery_id(suffix + 10), queue.id);
        job.state = JobState::Succeeded;
        auto run  = f.storage.make_run(recovery_id(suffix + 100), job, RunState::Succeeded);
        f.storage.insert_job(job);
        f.storage.insert_run(run);
        overrides.push_back(std::move(run));
    }
    f.create_runtime();
    REQUIRE(f.run([&] {
        REQUIRE(f.runtime->state() == RuntimeState::Serving);
        auto* retention = RuntimeTestAccess::retention(*f.runtime);
        REQUIRE(retention != nullptr);
        f.storage.require_run(inherited); // Activation arms work without purging synchronously.
        bool swept = false;
        retention->batch_completed.connect(f.runtime.get(), [](RetentionPurgeCounts const& counts) {
            CHECK(counts.runs + counts.jobs + counts.queues <= 1);
        });
        retention->sweep_completed.connect(f.runtime.get(), [&](RetentionPurgeCounts const& counts) {
            CHECK(counts.runs == (inherited_retention == 0s ? 1U : 2U));
            swept = true;
        });
        auto before = Clock::now();
        for (int batch = 0; batch < 20 && !swept; ++batch) {
            jb::core::priv::EventLoopTestAccess::fire_next_timer(*f.loop.loop);
        }
        auto after = Clock::now();
        REQUIRE(swept);
        auto deadline = jb::core::priv::EventLoopTestAccess::next_timer_deadline(*f.loop.loop);
        REQUIRE(deadline);
        CHECK(*deadline >= before + 37s);
        CHECK(*deadline <= after + 37s);
        detail::RunRepository runs{f.storage.database, f.storage.registry};
        CHECK(runs.find_by_id(inherited.run.id)->has_value() == (inherited_retention == 0s));
        f.storage.require_run(overrides.front());
        CHECK_FALSE(runs.find_by_id(overrides.back().run.id)->has_value());
        f.runtime->request_stop();
        return EXIT_SUCCESS;
    }) == EXIT_SUCCESS);
    CHECK(jb::core::priv::EventLoopTestAccess::active_timer_count(*f.loop.loop) == 0);

    auto const records = logs.capture->records();
    auto const swept =
        std::ranges::find_if(records, [](auto const& message) { return message.event == "jobud.retention.completed"; });
    REQUIRE(swept != records.end());
    CHECK(swept->level == LogLevel::Info);
    CHECK(swept->message == "Retention sweep removed eligible records.");
    REQUIRE(swept->fields.size() == 4);
    CHECK(swept->fields.at("runs").as_uint() == (inherited_retention == 0s ? 1U : 2U));
    CHECK(swept->fields.at("idempotency_records").as_uint() == 0);
    CHECK(swept->fields.at("jobs").as_uint() == 0);
    CHECK(swept->fields.at("queues").as_uint() == 0);
}

TEST_CASE("Daemon retention batch receivers may synchronously request a non-SQL stop")
{
    RuntimeFixture fixture;
    fixture.create_runtime();
    bool stopped = false;
    REQUIRE(fixture.run([&] {
        REQUIRE(fixture.runtime->state() == RuntimeState::Serving);
        auto* retention = RuntimeTestAccess::retention(*fixture.runtime);
        REQUIRE(retention != nullptr);
        retention->batch_completed.connect(fixture.runtime.get(), [&](RetentionPurgeCounts const&) {
            auto calls = fixture.faults->calls;
            fixture.runtime->request_stop();
            fixture.runtime->request_stop();
            CHECK(fixture.faults->calls == calls);
            CHECK(fixture.runtime->state() == RuntimeState::Stopping);
            CHECK(fixture.record.destruction.empty());
            auto created = RuntimeTestAccess::management(*fixture.runtime)->create_queue({.name = "late"});
            REQUIRE_FALSE(created);
            CHECK(created.error().code == "jobu.service.stopping");
            stopped = true;
        });
        auto deadline = jb::core::priv::EventLoopTestAccess::next_timer_deadline(*fixture.loop.loop);
        REQUIRE(deadline);
        jb::core::priv::EventLoopTestAccess::fire_next_timer(*fixture.loop.loop);
        REQUIRE(stopped);
        CHECK(jb::core::priv::EventLoopTestAccess::active_timer_count(*fixture.loop.loop) == 0);
        auto calls = fixture.faults->calls;
        jb::core::priv::EventLoopTestAccess::fire_timers(*fixture.loop.loop, TimePoint::max());
        CHECK(fixture.faults->calls == calls);
        return EXIT_SUCCESS;
    }) == EXIT_SUCCESS);
    CHECK(fixture.runtime->state() == RuntimeState::Stopped);
    CHECK(fixture.record.destruction == std::vector<std::string>{"executor", "http"});
}

TEST_CASE("Daemon retention failure closes admission after cleanup without callback destruction")
{
    RuntimeFixture fixture;
    fixture.create_runtime();
    bool failed = false;
    REQUIRE(fixture.run([&] {
        REQUIRE(fixture.runtime->state() == RuntimeState::Serving);
        auto* retention = RuntimeTestAccess::retention(*fixture.runtime);
        REQUIRE(retention != nullptr);
        auto before = storage_snapshot(fixture.storage.database);
        retention->failed.connect(fixture.runtime.get(), [&](Error const& error) {
            failed = true;
            check_safe_error(error, "db.io");
            CHECK(fixture.runtime->state() == RuntimeState::Stopping);
            CHECK(fixture.runtime->exit_code() == EXIT_FAILURE);
            CHECK(fixture.record.destruction.empty());
            REQUIRE(fixture.storage.database.close());
            REQUIRE(fixture.storage.database.open());
            CHECK(storage_snapshot(fixture.storage.database) == before);
            auto created = RuntimeTestAccess::management(*fixture.runtime)->create_queue({.name = "late"});
            REQUIRE_FALSE(created);
            CHECK(created.error().code == "jobu.service.stopping");
            auto secret = RuntimeTestAccess::secrets(*fixture.runtime)->set({.name = "late"});
            REQUIRE_FALSE(secret);
            CHECK(secret.error().code == "jobu.service.stopping");
            CHECK(RuntimeTestAccess::scheduler(*fixture.runtime)->state() == SchedulerState::Shutdown);
        });
        fixture.faults->faults.push_back({
            .at    = {.boundary = "connection", .operation = DatabaseOperation::Begin},
            .error = fault_error()
        });
        auto deadline = jb::core::priv::EventLoopTestAccess::next_timer_deadline(*fixture.loop.loop);
        REQUIRE(deadline);
        jb::core::priv::EventLoopTestAccess::fire_next_timer(*fixture.loop.loop);
        REQUIRE(failed);
        require_consumed_faults(*fixture.faults);
        auto calls = fixture.faults->calls;
        REQUIRE_FALSE(retention->start());
        jb::core::priv::EventLoopTestAccess::fire_timers(*fixture.loop.loop, TimePoint::max());
        CHECK(fixture.faults->calls == calls);
        return EXIT_SUCCESS;
    }) == EXIT_FAILURE);
    CHECK(fixture.runtime->state() == RuntimeState::Stopped);
    CHECK(jb::core::priv::EventLoopTestAccess::active_timer_count(*fixture.loop.loop) == 0);
    CHECK(fixture.record.destruction == std::vector<std::string>{"executor", "http"});
}

TEST_CASE("Daemon activation failures never announce readiness and unwind every timer", "[jobud][startup][fault]")
{
    OperationalLogGuard logs;
    RuntimeFixture      f;
    bool                dispatched = false;
    SECTION("telemetry rejects its policy before dispatch")
    {
        f.options.telemetry_checkpoint_interval = 0s;
    }
    SECTION("retention rejects its policy after listening")
    {
        f.options.history_batch_size = 0;
        dispatched                   = true;
    }
    auto seeded = f.seed();
    f.create_runtime();
    REQUIRE(f.run([] {
        FAIL("failed activation must not enter the event loop");
        return EXIT_SUCCESS;
    }) == EXIT_FAILURE);
    CHECK(f.record.starts.size() == (dispatched ? 1 : 0));
    CHECK(jb::core::priv::EventLoopTestAccess::active_timer_count(*f.loop.loop) == 0);
    CHECK_FALSE(std::filesystem::exists(f.options.socket_path));
    auto records = logs.capture->records();
    CHECK(std::ranges::none_of(records, [](auto const& entry) { return entry.event == "jobud.ready"; }));
    REQUIRE(records.back().event == "jobud.failed");
    CHECK(records.back().fields.at("subsystem").as_string() == (dispatched ? "retention_start" : "telemetry_start"));
    if (dispatched) {
        f.require_running(seeded);
    }
    else {
        f.storage.require_run(seeded);
    }
}

TEST_CASE("Daemon observes early signals around every new activation boundary", "[jobud][startup][signal]")
{
    auto                phase = GENERATE(0, 1, 2, 3);
    OperationalLogGuard logs;
    RuntimeFixture      f;
    bool                signaled = false;
    f.create_runtime([&] {
        auto timers  = jb::core::priv::EventLoopTestAccess::active_timer_count(*f.loop.loop);
        // An empty scheduler has no timer. These conditions distinguish runner construction,
        // accounting activation, successful listen, and asynchronous maintenance activation.
        bool reached = (phase == 0 && f.factory_calls != 0) ||
                       (phase == 1 && timers == 1 && f.runtime->state() == RuntimeState::Recovering) ||
                       (phase == 2 && f.runtime->state() == RuntimeState::Serving && timers == 1) ||
                       (phase == 3 && f.runtime->state() == RuntimeState::Serving && timers == 2);
        signaled     = signaled || reached;
        return signaled;
    });
    REQUIRE(f.run([] {
        FAIL("early termination must not enter the event loop");
        return EXIT_FAILURE;
    }) == EXIT_SUCCESS);
    REQUIRE(signaled);
    CHECK(f.record.starts.empty());
    CHECK(f.record.destruction == std::vector<std::string>{"executor", "http"});
    CHECK(jb::core::priv::EventLoopTestAccess::active_timer_count(*f.loop.loop) == 0);
    CHECK_FALSE(std::filesystem::exists(f.options.socket_path));
    auto records = logs.capture->records();
    CHECK(std::ranges::none_of(records, [](auto const& entry) { return entry.event == "jobud.ready"; }));
}

TEST_CASE("Daemon synchronous startup shutdown captures telemetry without reentrant SQL", "[jobud][startup][stop]")
{
    RuntimeFixture f;
    auto           seeded = f.seed();
    f.record.on_start     = [&] {
        auto calls = f.faults->calls;
        f.runtime->request_stop();
        CHECK(f.faults->calls == calls);
        CHECK(f.record.destruction.empty());
    };
    f.create_runtime();
    REQUIRE(f.run([] {
        FAIL("synchronous shutdown must prevent listening");
        return EXIT_FAILURE;
    }) == EXIT_SUCCESS);
    detail::RunRepository runs{f.storage.database, f.storage.registry};
    CHECK(runs.find_by_id(seeded.run.id)->value().state == RunState::Running);
    detail::WaitRepository timing{f.storage.database};
    CHECK(timing.read(seeded.run.id)->quality == detail::WaitQuality::Partial);
    CHECK_FALSE(timing.read(seeded.run.id)->open_epoch);
    CHECK(jb::core::priv::EventLoopTestAccess::active_timer_count(*f.loop.loop) == 0);
    CHECK_FALSE(std::filesystem::exists(f.options.socket_path));
}

TEST_CASE("Daemon startup failures unwind runners without terminalizing durable attempts")
{
    OperationalLogGuard logs;
    RuntimeFixture fixture;
    auto           seeded = fixture.seed();
    bool           listener_failure{false};
    SECTION("scheduler startup")
    {
        fixture.options.cli_concurrency = 0;
    }
    SECTION("listener after dispatch")
    {
        listener_failure            = true;
        fixture.options.socket_path = fixture.storage.directory.path() / "missing\nparent" / "daemon.sock";
    }
    fixture.create_runtime();
    auto result = fixture.run([] {
        FAIL("must not enter event loop");
        return EXIT_SUCCESS;
    });
    REQUIRE(result == EXIT_FAILURE);
    REQUIRE(fixture.factory_calls == 1);
    REQUIRE(fixture.record.destruction == std::vector<std::string>{"executor", "http"});
    if (listener_failure) {
        auto const records = logs.capture->records();
        REQUIRE(records.back().event == "jobud.failed");
        auto const& fields = records.back().fields;
        CHECK(fields.at("code").as_string() == "jobud.listen.failed");
        CHECK(fields.at("operation").as_string() == "bind");
        CHECK(fields.at("socket_path").as_string().ends_with("missing\\x0aparent/daemon.sock"));
        CHECK(std::ranges::none_of(records, [](auto const& entry) { return entry.event == "jobud.ready"; }));
        REQUIRE(fixture.record.starts.size() == 1);
        fixture.require_running(seeded);
    }
    else {
        REQUIRE(fixture.record.starts.empty());
        fixture.storage.require_run(seeded);
    }
    REQUIRE_FALSE(std::filesystem::exists(fixture.options.socket_path));
}

TEST_CASE("Daemon signal polling skips startup and preserves successful exit")
{
    RuntimeFixture fixture;
    fixture.seed();
    bool stop{false};
    SECTION("before recovery")
    {
        stop = true;
    }
    SECTION("during recovery")
    {}
    fixture.create_runtime([&] { return stop || fixture.runtime->state() == RuntimeState::Recovering; });
    REQUIRE(fixture.run([] {
        FAIL("must not enter event loop");
        return EXIT_FAILURE;
    }) == EXIT_SUCCESS);
    REQUIRE(fixture.factory_calls == 0);
    REQUIRE_FALSE(std::filesystem::exists(fixture.options.socket_path));
}

TEST_CASE("Daemon signal during synchronous dispatch prevents listening and further dispatch")
{
    RuntimeFixture fixture;
    auto           first  = fixture.seed();
    auto           second = fixture.seed(2);
    bool           signal_requested{false};
    fixture.record.on_start = [&] { signal_requested = true; };
    fixture.create_runtime([&] { return signal_requested; });
    REQUIRE(fixture.run([] {
        FAIL("must not enter event loop");
        return EXIT_FAILURE;
    }) == EXIT_SUCCESS);
    REQUIRE(fixture.record.starts.size() == 1);
    fixture.require_running(first);
    fixture.storage.require_run(second);
    REQUIRE_FALSE(std::filesystem::exists(fixture.options.socket_path));
}

TEST_CASE("Daemon gates remain latched through final task drains and retained completions")
{
    RuntimeFixture fixture;
    auto           seeded = fixture.seed();
    fixture.create_runtime();
    bool drained{false};
    auto result = fixture.run([&] {
        auto* management = RuntimeTestAccess::management(*fixture.runtime);
        auto* scheduler  = RuntimeTestAccess::scheduler(*fixture.runtime);
        REQUIRE(fixture.loop.loop->post([&, management, scheduler] {
            fixture.runtime->request_stop();
            fixture.runtime->request_stop();
            // This task is added after the normal task snapshot. It executes in run()'s final drain.
            REQUIRE(fixture.loop.loop->post([&, management, scheduler] {
                drained = true;
                REQUIRE(fixture.record.destruction.empty());
                REQUIRE(scheduler->state() == SchedulerState::Shutdown);
                REQUIRE_FALSE(scheduler->start());
                auto created = management->create_queue({.name = "late"});
                REQUIRE_FALSE(created);
                REQUIRE(created.error().code == "jobu.service.stopping");
                auto secret = RuntimeTestAccess::secrets(*fixture.runtime)->set({.name = "late"});
                REQUIRE_FALSE(secret);
                REQUIRE(secret.error().code == "jobu.service.stopping");
                fixture.record.completions.front()(success(fixture.record.starts.front().key));
                fixture.require_running(seeded);
            }));
        }));
        return fixture.loop.loop->run() ? EXIT_SUCCESS : EXIT_FAILURE;
    });
    REQUIRE(result == EXIT_SUCCESS);
    REQUIRE(drained);
    fixture.runtime.reset();
    // Child-to-group callbacks borrow their owners; post-destruction scheduler-token tests live separately.
    fixture.require_running(seeded);
}

TEST_CASE("Daemon HTTP shared failure wins before failed completion persistence")
{
    RuntimeFixture fixture;
    auto           cli  = fixture.seed();
    auto           http = fixture.seed(2, JobType::Http);
    fixture.seed(3);
    fixture.seed(4, JobType::Http);
    fixture.create_runtime();
    auto result = fixture.run([&] {
        REQUIRE(fixture.http->pending_request_ids().size() == 1);
        auto const calls = fixture.faults->calls.size();
        REQUIRE(fixture.http->inject_shared_failure(failure()));
        REQUIRE(fixture.runtime->state() == RuntimeState::Stopping);
        REQUIRE(fixture.record.destruction.empty());
        fixture.record.completions.front()(success(fixture.record.starts.front().key));
        auto rejected = RuntimeTestAccess::management(*fixture.runtime)->create_queue({.name = "late"});
        REQUIRE_FALSE(rejected);
        REQUIRE(rejected.error().code == "jobu.service.stopping");
        auto secret = RuntimeTestAccess::secrets(*fixture.runtime)->set({.name = "late"});
        REQUIRE_FALSE(secret);
        REQUIRE(secret.error().code == "jobu.service.stopping");
        REQUIRE(fixture.faults->calls.size() == calls);
        REQUIRE(fixture.record.starts.size() == 1);
        REQUIRE(fixture.http->start_records().size() == 1);
        fixture.require_running(cli);
        fixture.require_running(http);
        fixture.runtime->request_stop();
        return EXIT_SUCCESS;
    });
    REQUIRE(result == EXIT_FAILURE);
    REQUIRE(fixture.record.destruction == std::vector<std::string>{"executor", "http"});
    fixture.require_running(cli);
    fixture.require_running(http);
}

TEST_CASE("Daemon scheduler failure shuts management admission before the notifying callback returns")
{
    RuntimeFixture fixture;
    auto           seeded = fixture.seed();
    fixture.create_runtime();
    auto result = fixture.run([&] {
        // A mismatched completion identity is a fatal scheduler invariant, not a normal failed job.
        fixture.record.completions.front()(success({.run_id = recovery_id(999), .attempt_number = 1}));
        REQUIRE(fixture.runtime->state() == RuntimeState::Stopping);
        REQUIRE(RuntimeTestAccess::scheduler(*fixture.runtime)->state() == SchedulerState::Failed);
        auto secret = RuntimeTestAccess::secrets(*fixture.runtime)->erase("late");
        REQUIRE_FALSE(secret);
        REQUIRE(secret.error().code == "jobu.service.stopping");
        auto rejected = RuntimeTestAccess::management(*fixture.runtime)->create_queue({.name = "late"});
        REQUIRE_FALSE(rejected);
        REQUIRE(rejected.error().code == "jobu.service.stopping");
        REQUIRE(fixture.record.destruction.empty());
        fixture.record.completions.front()(success(fixture.record.starts.front().key));
        fixture.require_running(seeded);
        return EXIT_SUCCESS;
    });
    REQUIRE(result == EXIT_FAILURE);
    fixture.require_running(seeded);
}

TEST_CASE("Daemon connection admission stays closed during already-ready listener callbacks")
{
    RuntimeFixture fixture;
    auto           cli  = fixture.seed();
    auto           http = fixture.seed(2, JobType::Http);
    fixture.create_runtime();
    REQUIRE(fixture.run([&] {
        auto const listener_fd = fixture.loop.backend->last_added_fd;
        auto       callback    = jb::core::priv::EventLoopTestAccess::fd_callback(*fixture.loop.loop, listener_fd);
        REQUIRE(callback);
        jb::net::LocalSocket client;
        client.connect_to_server(fixture.options.socket_path);
        REQUIRE(client.state() != jb::net::LocalSocketState::Unconnected);
        fixture.runtime->request_stop();
        auto const calls = fixture.faults->calls.size();

        // Simulate a listener readiness notification already present in the current poll batch.
        // The listener is still alive, but its notification must not transfer a connection to RPC.
        callback(listener_fd, FdEvent::Read);
        REQUIRE(RuntimeTestAccess::rpc(*fixture.runtime)->connection_count() == 0);
        REQUIRE(fixture.record.destruction.empty());
        fixture.record.completions.front()(success(fixture.record.starts.front().key));
        REQUIRE(fixture.faults->calls.size() == calls);
        fixture.require_running(cli);
        fixture.require_running(http);
        return EXIT_SUCCESS;
    }) == EXIT_SUCCESS);
    REQUIRE_FALSE(std::filesystem::exists(fixture.options.socket_path));
}

TEST_CASE("Daemon management failure gates buffered RPC requests without destroying callback owners")
{
    RuntimeFixture fixture;
    auto           seeded = fixture.seed();
    fixture.create_runtime();
    auto result = fixture.run([&] {
        auto* server = RuntimeTestAccess::rpc(*fixture.runtime);
        auto  device = std::make_unique<MemoryIODevice>();
        auto* peer   = device.get();
        device->open();
        REQUIRE(server->add_connection(std::move(device)));
        {
            jb::db::Query query{fixture.storage.database};
            REQUIRE(query.exec("CREATE TRIGGER fail_queue BEFORE INSERT ON jobu_queues "
                               "WHEN NEW.name = 'first' BEGIN SELECT RAISE(ABORT, 'sensitive SQL'); END"));
        }
        peer->inject_input(request("queue.create", "first") + request("queue.create", "second"));
        REQUIRE(fixture.runtime->state() == RuntimeState::Stopping);
        REQUIRE(fixture.record.destruction.empty());
        REQUIRE(server->connection_count() == 1);
        REQUIRE(peer->written_data().find("jobu.service.stopping") != std::string::npos);
        REQUIRE(peer->written_data().find("sensitive SQL") == std::string::npos);
        fixture.record.completions.front()(success(fixture.record.starts.front().key));
        fixture.require_running(seeded);
        return EXIT_SUCCESS;
    });
    REQUIRE(result == EXIT_FAILURE);
    REQUIRE(fixture.runtime->state() == RuntimeState::Stopped);
    fixture.require_running(seeded);
}

TEST_CASE("Daemon injected mutation failures gate buffered requests and retained completions")
{
    for (auto const* scenario : {"write", "acknowledgement", "conflict_rollback"}) {
        DYNAMIC_SECTION(scenario)
        {
            RuntimeFixture fixture;
            auto           seeded       = fixture.seed();
            bool const     conflict     = std::string_view{scenario} == "conflict_rollback";
            bool const     acknowledged = std::string_view{scenario} == "acknowledgement";
            if (conflict) {
                auto queue = recovery_queue(recovery_id(9));
                queue.name = "first";
                fixture.storage.insert_queue(queue);
            }
            fixture.create_runtime();
            auto result = fixture.run([&] {
                auto* server  = RuntimeTestAccess::rpc(*fixture.runtime);
                auto* service = RuntimeTestAccess::management(*fixture.runtime);
                auto  device  = std::make_unique<MemoryIODevice>();
                auto* peer    = device.get();
                device->open();
                REQUIRE(server->add_connection(std::move(device)));

                std::size_t calls_at_failure = 0;
                std::size_t failures         = 0;
                auto        connection       = service->failed.connect(service, [&](Error const& error) {
                    ++failures;
                    calls_at_failure = fixture.faults->calls.size();
                    check_safe_error(error, "db.io");
                });
                auto fault = DatabaseCall{.boundary = "management.queue", .operation = DatabaseOperation::Execute};
                if (conflict || acknowledged) {
                    fault = {
                        .boundary  = "connection",
                        .operation = conflict ? DatabaseOperation::Rollback : DatabaseOperation::Commit,
                        .phase     = acknowledged ? DatabaseFaultPhase::AfterSuccess : DatabaseFaultPhase::Before,
                    };
                }
                fixture.faults->faults.push_back({.at = fault, .error = fault_error()});
                // Both frames are already admitted. The second must reach the management gate after
                // the first latched failure, with owners alive until this event-loop stack unwinds.
                peer->inject_input(request("queue.create", "first") + request("queue.create", "second"));
                CHECK(fixture.runtime->state() == RuntimeState::Stopping);
                CHECK(fixture.record.destruction.empty());
                CHECK(server->connection_count() == 1);
                CHECK(failures == 1U);
                REQUIRE(calls_at_failure > 0U);
                CHECK(fixture.faults->calls.size() == calls_at_failure);
                CHECK(peer->written_data().find("jobu.service.stopping") != std::string::npos);
                CHECK(peer->written_data().find("private-backend-marker") == std::string::npos);
                fixture.record.completions.front()(success(fixture.record.starts.front().key));
                auto secret = RuntimeTestAccess::secrets(*fixture.runtime)->set({.name = "late"});
                CHECK_FALSE(secret);
                CHECK(secret.error().code == "jobu.service.stopping");
                CHECK(fixture.faults->calls.size() == calls_at_failure);
                connection.disconnect();
                return EXIT_SUCCESS;
            });
            CHECK(result == EXIT_FAILURE);
            require_consumed_faults(*fixture.faults);
            CHECK(fixture.runtime->state() == RuntimeState::Stopped);
            fixture.runtime.reset();
            fixture.storage.reopen();
            fixture.require_running(seeded);
            jb::db::Query query{fixture.storage.database};
            REQUIRE(query.exec("SELECT name FROM jobu_queues WHERE name IN ('first', 'second') ORDER BY name"));
            auto next = query.next();
            REQUIRE(next);
            CHECK(*next == (acknowledged || conflict));
            if (*next) {
                CHECK(query.value(0) == jb::db::make_text("first"));
                auto end = query.next();
                REQUIRE(end);
                CHECK_FALSE(*end);
            }
        }
    }
}

TEST_CASE("Daemon records event-loop failure and fatal errors after a normal stop")
{
    RuntimeFixture fixture;
    auto           seeded = fixture.seed();
    fixture.create_runtime();
    bool late_failure{false};
    SECTION("poll failure")
    {
        fixture.loop.backend->poll_result = -1;
    }
    SECTION("fatal after signal")
    {
        late_failure = true;
    }
    auto result = fixture.run([&] {
        if (late_failure) {
            fixture.runtime->request_stop();
            fixture.runtime->fail("test", failure());
            return EXIT_SUCCESS;
        }
        return fixture.loop.loop->run() ? EXIT_SUCCESS : EXIT_FAILURE;
    });
    REQUIRE(result == EXIT_FAILURE);
    REQUIRE(fixture.runtime->state() == RuntimeState::Stopped);
    REQUIRE(fixture.record.destruction == std::vector<std::string>{"executor", "http"});
    fixture.require_running(seeded);
    REQUIRE(fixture.run([] {
        FAIL("must not restart");
        return EXIT_SUCCESS;
    }) == EXIT_FAILURE);
}

TEST_CASE("Daemon closes statistics reads when their storage fails fatally")
{
    RuntimeFixture fixture;
    fixture.seed(1, JobType::Cli, RunState::Succeeded);
    fixture.create_runtime();
    fixture.faults->classify = [](std::string_view sql) {
        return sql.starts_with("SELECT r.state AS run_state") ? "statistics.runs" : "other";
    };

    auto result = fixture.run([&] {
        auto* statistics = RuntimeTestAccess::statistics(*fixture.runtime);
        REQUIRE(statistics != nullptr);
        fixture.faults->faults.push_back({
            .at    = {.boundary = "statistics.runs", .operation = DatabaseOperation::Execute},
            .error = fault_error("db.corrupt"),
        });

        auto const request = StatisticsRequest{};
        auto       read    = statistics->read(request, StatisticsScope::System);
        REQUIRE_FALSE(read);
        CHECK(read.error().code == "db.corrupt");
        CHECK(fixture.runtime->state() == RuntimeState::Stopping);
        auto stopped = statistics->read(request, StatisticsScope::System);
        REQUIRE_FALSE(stopped);
        CHECK(stopped.error().code == "jobu.service.stopping");
        return EXIT_SUCCESS;
    });
    CHECK(result == EXIT_FAILURE);
    require_consumed_faults(*fixture.faults);
}

TEST_CASE("Daemon runner factory failure never enters serving")
{
    RuntimeFixture fixture;
    bool           stop{false};
    bool           fail_factory{false};
    SECTION("failure after constructing runner infrastructure")
    {
        fail_factory = true;
    }
    SECTION("signal after constructing runner infrastructure")
    {}
    fixture.create_runtime([&] { return stop; });
    REQUIRE(fixture.runtime->run(
                [&] {
                    auto runners = fixture.make_runners();
                    if (fail_factory) {
                        return RunnersResult::failure(failure());
                    }
                    stop = true;
                    return runners;
                },
                [] {
                    FAIL("must not enter event loop");
                    return EXIT_SUCCESS;
                }) == (fail_factory ? EXIT_FAILURE : EXIT_SUCCESS));
    REQUIRE(fixture.runtime->state() == RuntimeState::Stopped);
    REQUIRE(fixture.record.starts.empty());
    REQUIRE(fixture.record.destruction == std::vector<std::string>{"executor", "http"});
    REQUIRE_FALSE(std::filesystem::exists(fixture.options.socket_path));
}

TEST_CASE("Daemon schema rollback poisoning prevents recovery and serving")
{
    RuntimeFixture fixture;
    fixture.seed(1, JobType::Http, RunState::Running);
    fixture.create_runtime();
    fixture.faults->faults.push_back({
        .at    = {.boundary = "connection", .operation = DatabaseOperation::Commit},
        .error = fault_error(),
    });
    fixture.faults->faults.push_back({
        .at    = {.boundary = "connection", .operation = DatabaseOperation::Rollback},
        .error = fault_error(),
    });

    // Exercise the same schema-result/fatal gate used in main, with a real SQLite rollback failure.
    auto schema = jb::jobu::sqlite::ensure_schema(fixture.storage.database);
    REQUIRE_FALSE(schema);
    REQUIRE(fixture.storage.database.is_poisoned());
    require_consumed_faults(*fixture.faults);
    fixture.runtime->fail("schema", schema.error());
    auto const calls_before_run = fixture.faults->calls.size();
    CHECK(fixture.run([] {
        FAIL("schema failure must not enter the event loop");
        return EXIT_SUCCESS;
    }) == EXIT_FAILURE);
    CHECK(fixture.faults->calls.size() == calls_before_run);
    CHECK(fixture.factory_calls == 0);
    CHECK(fixture.record.starts.empty());
    CHECK_FALSE(std::filesystem::exists(fixture.options.socket_path));
    CHECK(fixture.runtime->state() == RuntimeState::Stopped);
}

TEST_CASE("Daemon secret failures gate management and retained completion persistence before failure returns")
{
    for (auto const* scenario : {"write", "acknowledgement", "missing_rollback", "snapshot_read", "reference_write"}) {
        DYNAMIC_SECTION(scenario)
        {
            RuntimeFixture fixture;
            auto           seeded = fixture.seed();
            fixture.create_runtime();
            auto result = fixture.run([&] {
                auto* secrets    = RuntimeTestAccess::secrets(*fixture.runtime);
                auto* management = RuntimeTestAccess::management(*fixture.runtime);
                auto* server     = RuntimeTestAccess::rpc(*fixture.runtime);
                auto  device     = std::make_unique<MemoryIODevice>();
                auto* peer       = device.get();
                device->open();
                REQUIRE(server->add_connection(std::move(device)));
                bool const references = std::string_view{scenario} == "reference_write";
                if (references) {
                    REQUIRE(secrets->set({.name = "token"}));
                }
                bool       observed        = false;
                auto&      failure_signal  = references ? management->failed : secrets->failed;
                auto       connection      = failure_signal.connect(secrets, [&](Error const& error) {
                    // The runtime's earlier receiver must close every gate without destroying the active service.
                    observed = true;
                    check_safe_error(error, "db.io");
                    CHECK(fixture.runtime->state() == RuntimeState::Stopping);
                    CHECK(RuntimeTestAccess::scheduler(*fixture.runtime)->state() == SchedulerState::Shutdown);
                    CHECK(fixture.record.destruction.empty());
                    auto const calls = fixture.faults->calls.size();
                    fixture.record.completions.front()(success(fixture.record.starts.front().key));
                    CHECK(fixture.faults->calls.size() == calls);
                });
                bool const missing         = std::string_view{scenario} == "missing_rollback";
                bool const acknowledgement = std::string_view{scenario} == "acknowledgement";
                auto       fault = DatabaseCall{.boundary = "secrets.insert", .operation = DatabaseOperation::Execute};
                if (missing || acknowledgement) {
                    fault = {
                        .boundary  = "connection",
                        .operation = missing ? DatabaseOperation::Rollback : DatabaseOperation::Commit,
                        .phase     = acknowledgement ? DatabaseFaultPhase::AfterSuccess : DatabaseFaultPhase::Before,
                    };
                }
                bool const snapshot = std::string_view{scenario} == "snapshot_read";
                if (snapshot) {
                    fault = {.boundary = "secrets.snapshots", .operation = DatabaseOperation::Fetch};
                }
                if (references) {
                    fault = {
                        .boundary  = "management.references",
                        .operation = DatabaseOperation::Execute,
                        .phase     = DatabaseFaultPhase::AfterSuccess,
                    };
                }
                fixture.faults->faults.push_back({.at = fault, .error = fault_error()});
                if (references) {
                    auto payload = parse_json(R"({"command":"/bin/tool","arguments":[{"secret":"token"}]})");
                    REQUIRE(payload);
                    auto created = management->create_job(
                        {.queue = recovery_id(1), .schedule = OnceSchedule{UtcTimePoint{180s}}, .payload = *payload});
                    REQUIRE_FALSE(created);
                    check_safe_error(created.error(), "db.io");
                }
                else if (missing || snapshot) {
                    auto erased = secrets->erase("missing");
                    REQUIRE_FALSE(erased);
                    check_safe_error(erased.error(), "db.io");
                }
                else {
                    auto set = secrets->set({.name = "token"});
                    REQUIRE_FALSE(set);
                    check_safe_error(set.error(), "db.io");
                }
                REQUIRE(observed);
                auto const calls    = fixture.faults->calls.size();
                auto       rejected = management->create_queue({.name = "late"});
                REQUIRE_FALSE(rejected);
                CHECK(rejected.error().code == "jobu.service.stopping");
                auto late_secret = secrets->set({.name = "late"});
                REQUIRE_FALSE(late_secret);
                CHECK(late_secret.error().code == "jobu.service.stopping");
                // The existing connection can still deliver buffered frames before teardown; service admission wins.
                peer->inject_input(request("queue.create", "buffered"));
                CHECK(peer->written_data().find("jobu.service.stopping") != std::string::npos);
                CHECK(fixture.faults->calls.size() == calls);
                connection.disconnect();
                return EXIT_SUCCESS;
            });
            CHECK(result == EXIT_FAILURE);
            require_consumed_faults(*fixture.faults);
            CHECK(fixture.runtime->state() == RuntimeState::Stopped);
            fixture.runtime.reset();
            fixture.storage.reopen();
            fixture.require_running(seeded);
        }
    }
}

TEST_CASE("Daemon capabilities follow every registered Phase 8 server method", "[jobud][secret][rpc]")
{
    RuntimeFixture fixture;
    auto           seeded = fixture.seed();
    fixture.create_runtime();
    auto result = fixture.run([&] {
        auto* secrets = RuntimeTestAccess::secrets(*fixture.runtime);
        REQUIRE(secrets->set({.name = "token"}));
        REQUIRE(secrets->erase("token"));
        CHECK(fixture.runtime->state() == RuntimeState::Serving);
        CHECK(fixture.record.starts.size() == 1);
        fixture.require_running(seeded);

        RuntimeRpcEndpoint endpoint{*RuntimeTestAccess::rpc(*fixture.runtime)};
        auto               info    = endpoint.call("system.info", JsonValue{.data = JsonValue::Object{}});
        auto const&        fields  = rpc_result(info).as_object();
        auto const&        methods = fields.at("capabilities").as_array();
        auto const&        api     = fields.at("api_version").as_object();
        CHECK(api.at("major").as_uint() == jb::jobu::detail::rpc_api_version_major);
        CHECK(api.at("minor").as_uint() == jb::jobu::detail::rpc_api_version_minor);
        REQUIRE(methods.size() == 30U);
        for (auto index = std::size_t{1}; index < methods.size(); ++index) {
            CHECK(methods[index - 1U].as_string() < methods[index].as_string());
        }
        for (auto const* name : {
                 "system.info",  "system.stats",  "queue.create",  "queue.get",         "queue.list",
                 "queue.update", "queue.suspend", "queue.resume",  "queue.delete",      "queue.stats",
                 "job.create",   "job.get",       "job.list",      "job.update",        "job.suspend",
                 "job.resume",   "job.move",      "job.delete",    "job.run_now",       "run.get",
                 "run.list",     "run.cancel",    "attempt.get",   "attempt.list",      "attempt.output",
                 "secret.set",   "secret.list",   "secret.delete", "schedule.validate", "schedule.next",
             }) {
            CHECK(RuntimeTestAccess::rpc(*fixture.runtime)->has_method(name));
            CHECK(std::ranges::count_if(methods,
                                        [name](JsonValue const& value) { return value.as_string() == name; }) == 1);
        }
        CHECK_FALSE(RuntimeTestAccess::rpc(*fixture.runtime)->has_method("secret.get"));

        auto set_request = set_secret_request_to_json({
            .name  = "rpc.token",
            .value = {std::byte{0x00}, std::byte{0xff}},
        });
        REQUIRE(set_request);
        auto set = endpoint.call("secret.set", *set_request);
        CHECK(rpc_result(set).as_object().at("name").as_string() == "rpc.token");
        auto listed = endpoint.call("secret.list", JsonValue{.data = JsonValue::Object{}});
        CHECK_FALSE(rpc_result(listed).as_object().at("items").as_array().empty());
        auto delete_request = secret_delete_request_to_json("rpc.token");
        REQUIRE(delete_request);
        auto removed = endpoint.call("secret.delete", *delete_request);
        CHECK(rpc_result(removed).is_null());

        fixture.runtime->request_stop();
        auto blocked_set = set_secret_request_to_json({.name = "blocked"});
        REQUIRE(blocked_set);
        check_application_error(endpoint.call("secret.set", *blocked_set), "unavailable", "jobu.service.stopping");
        check_application_error(endpoint.call("secret.delete", *delete_request),
                                "unavailable",
                                "jobu.service.stopping");
        CHECK(rpc_result(endpoint.call("secret.list", JsonValue{.data = JsonValue::Object{}})).is_object());
        return EXIT_SUCCESS;
    });
    CHECK(result == EXIT_SUCCESS);
}

TEST_CASE("Daemon history and statistics RPC read retained data without exposing secret values",
          "[jobud][history][rpc]")
{
    RuntimeFixture fixture;
    auto           scheduled   = fixture.seed();
    auto           terminal    = fixture.seed(2, JobType::Cli, RunState::Succeeded);
    auto           other_queue = recovery_queue(recovery_id(2));
    fixture.storage.insert_queue(other_queue);
    auto other_job                   = fixture.storage.make_job(recovery_id(22), other_queue.id);
    other_job.state                  = JobState::Succeeded;
    auto other_run                   = fixture.storage.make_run(recovery_id(202), other_job, RunState::Succeeded);
    auto captured                    = ByteBuffer(65'536U, std::byte{0xff});
    other_run.attempts.back().output = jb::jobu::detail::AttemptOutput{.stdout_bytes = captured};
    fixture.storage.insert_job(other_job);
    fixture.storage.insert_run(other_run);
    fixture.create_runtime();

    auto result = fixture.run([&] {
        RuntimeRpcEndpoint endpoint{*RuntimeTestAccess::rpc(*fixture.runtime)};
        auto               run_request = run_get_request_to_json(scheduled.run.id);
        REQUIRE(run_request);
        auto run = run_details_from_json(rpc_result(endpoint.call("run.get", *run_request)), fixture.storage.registry);
        REQUIRE(run);
        CHECK(run->id == scheduled.run.id);
        CHECK(run->payload == scheduled.run.payload);

        auto listed = run_list_request_to_json(RunQuery{.limit = 1});
        REQUIRE(listed);
        auto first = run_page_from_json(rpc_result(endpoint.call("run.list", *listed)));
        REQUIRE(first);
        REQUIRE(first->items.size() == 1);
        REQUIRE(first->next_cursor);
        auto next_request = run_list_request_to_json(CursorRequest{*first->next_cursor});
        REQUIRE(next_request);
        auto next = run_page_from_json(rpc_result(endpoint.call("run.list", *next_request)));
        REQUIRE(next);
        REQUIRE(next->items.size() == 1);
        CHECK(next->items.front().id != first->items.front().id);
        auto invalid_continuation = *next_request;
        std::get<JsonValue::Object>(invalid_continuation.data).emplace("limit", JsonValue{.data = std::uint64_t{1}});
        CHECK(rpc_error(endpoint.call("run.list", invalid_continuation)).code ==
              static_cast<std::int64_t>(jb::rpc::ErrorCode::InvalidParams));

        auto attempt_request = attempt_get_request_to_json({.run_id = scheduled.run.id, .attempt_number = 1});
        REQUIRE(attempt_request);
        auto attempt = attempt_details_from_json(rpc_result(endpoint.call("attempt.get", *attempt_request)));
        REQUIRE(attempt);
        CHECK(attempt->state == AttemptState::Running);
        auto attempt_list_request = attempt_list_request_to_json(AttemptQuery{.run_id = scheduled.run.id});
        REQUIRE(attempt_list_request);
        auto attempts = attempt_page_from_json(rpc_result(endpoint.call("attempt.list", *attempt_list_request)));
        REQUIRE(attempts);
        REQUIRE(attempts->items.size() == 1);
        CHECK(attempts->items.front().attempt_number == 1);
        auto output_request = attempt_output_request_to_json({
            .attempt = {.run_id = scheduled.run.id, .attempt_number = 1},
            .channel = OutputChannel::Stdout,
        });
        REQUIRE(output_request);
        auto output = attempt_output_chunk_from_json(rpc_result(endpoint.call("attempt.output", *output_request)));
        REQUIRE(output);
        CHECK(output->status == OutputStatus::Pending);
        CHECK(output->data.empty());
        auto captured_request = attempt_output_request_to_json({
            .attempt = {.run_id = other_run.run.id, .attempt_number = 1},
            .channel = OutputChannel::Stdout,
            .limit   = 65'536,
        });
        REQUIRE(captured_request);
        auto captured_chunk =
            attempt_output_chunk_from_json(rpc_result(endpoint.call("attempt.output", *captured_request)));
        REQUIRE(captured_chunk);
        CHECK(captured_chunk->status == OutputStatus::Available);
        CHECK(captured_chunk->encoding == OutputEncoding::Base64);
        CHECK(captured_chunk->data == captured);

        auto stats_request = system_statistics_request_to_json(StatisticsRequest{
            .planned  = {.from = UtcTimePoint{0s}, .to = UtcTimePoint{200s}},
            .group_by = StatisticsGroupBy::Queue,
            .limit    = 1,
        });
        REQUIRE(stats_request);
        auto stats = statistics_page_from_json(rpc_result(endpoint.call("system.stats", *stats_request)));
        REQUIRE(stats);
        REQUIRE(stats->groups.size() == 1);
        REQUIRE(stats->next_cursor);
        auto stats_next = system_statistics_request_to_json(CursorRequest{*stats->next_cursor});
        REQUIRE(stats_next);
        auto continued = statistics_page_from_json(rpc_result(endpoint.call("system.stats", *stats_next)));
        REQUIRE(continued);
        REQUIRE(continued->groups.size() == 1);
        CHECK(continued->groups.front().key != stats->groups.front().key);

        auto queue_stats = queue_statistics_request_to_json(QueueStatisticsQuery{
            .selector   = other_queue.name,
            .statistics = {.planned = {.from = UtcTimePoint{0s}, .to = UtcTimePoint{200s}}},
        });
        REQUIRE(queue_stats);
        auto scoped = statistics_page_from_json(rpc_result(endpoint.call("queue.stats", *queue_stats)));
        REQUIRE(scoped);
        REQUIRE(scoped->groups.size() == 1);
        CHECK(scoped->groups.front().runs.total == 1);
        CHECK(scoped->measurement.runnable_wait == "monotonic_observed");
        check_application_error(endpoint.call("queue.stats", *stats_next),
                                "invalid_argument",
                                "jobu.statistics.invalid_cursor");

        auto options                      = jb::rpc::ServerOptions{};
        options.framing.max_body_bytes    = 200;
        options.response_limit_error_code = "jobu.response.too_large";
        jb::rpc::Server limited{options};
        REQUIRE(
            register_history_methods(limited, *RuntimeTestAccess::history(*fixture.runtime), fixture.storage.registry));
        RuntimeRpcEndpoint bounded{limited};
        check_application_error(bounded.call("run.get", *run_request), "resource_exhausted", "jobu.response.too_large");

        CHECK_FALSE(RuntimeTestAccess::rpc(*fixture.runtime)->has_method("secret.get"));
        CHECK(std::ranges::none_of(fixture.faults->calls,
                                   [](DatabaseCall const& call) { return call.boundary == "dispatch.secret"; }));
        CHECK(terminal.run.id != other_run.run.id);
        fixture.runtime->request_stop();
        return EXIT_SUCCESS;
    });
    CHECK(result == EXIT_SUCCESS);
}

TEST_CASE("Configured RPC framing batch and connection limits reach the daemon server", "[jobud][rpc][limits]")
{
    RuntimeFixture f;
    f.options.rpc_header_limit_bytes   = 1024;
    f.options.rpc_body_limit_bytes     = std::size_t{3} * 1024U * 1024U;
    f.options.rpc_read_buffer_capacity = f.options.rpc_body_limit_bytes + f.options.rpc_header_limit_bytes;
    f.options.rpc_queued_output_bytes  = f.options.rpc_read_buffer_capacity;
    f.options.rpc_max_batch_entries    = 2;
    f.options.rpc_max_connections      = 1;
    f.create_runtime();
    REQUIRE(f.run([&] {
        auto*       server = RuntimeTestAccess::rpc(*f.runtime);
        std::string error;
        server->connection_error.connect(f.runtime.get(),
                                         [&](jb::rpc::ConnectionId, Error const& value) { error = value.code; });
        auto  device = std::make_unique<MemoryIODevice>();
        auto* raw    = device.get();
        device->open();
        REQUIRE(server->add_connection(std::move(device)));
        auto extra = std::make_unique<MemoryIODevice>();
        extra->open();
        auto rejected = server->add_connection(std::move(extra));
        REQUIRE_FALSE(rejected);
        CHECK(rejected.error().code == "rpc.connection_limit");

        // Accept a body beyond both original framing and transport defaults.
        auto request_body = serialize_json(jb::rpc::detail::encode_request(std::uint64_t{1}, "system.info"));
        REQUIRE(request_body);
        auto padded = std::string(std::size_t{2} * 1024U * 1024U, ' ') + *request_body;
        auto framed = jb::rpc::frame_message(padded, {.max_body_bytes = f.options.rpc_body_limit_bytes});
        REQUIRE(framed);
        raw->inject_input(*framed);
        CHECK(error.empty());
        jb::rpc::StreamFramer framer;
        auto                  replies = framer.append(raw->take_written_data());
        REQUIRE(replies);
        REQUIRE(replies->size() == 1);
        auto parsed = parse_json(replies->front());
        REQUIRE(parsed);
        CHECK(parsed->as_object().contains("result"));

        auto batch = JsonValue::Array{};
        for (std::uint64_t id = 1; id <= 3; ++id) {
            batch.push_back(jb::rpc::detail::encode_request(id, "system.info"));
        }
        auto body = serialize_json({.data = batch});
        REQUIRE(body);
        raw->inject_input(jb::rpc::frame_message(*body).value());
        replies = framer.append(raw->take_written_data());
        REQUIRE(replies);
        REQUIRE(replies->size() == 1);
        auto rejected_batch = parse_json(replies->front());
        REQUIRE(rejected_batch);
        CHECK(rejected_batch->as_object().contains("error"));
        batch.pop_back();
        raw->inject_input(jb::rpc::frame_message(serialize_json({.data = batch}).value()).value());
        replies = framer.append(raw->take_written_data());
        REQUIRE(replies);
        REQUIRE(replies->size() == 1);
        auto accepted_batch = parse_json(replies->front());
        REQUIRE(accepted_batch);
        REQUIRE(accepted_batch->is_array());
        CHECK(accepted_batch->as_array().size() == 2);

        SECTION("configured header bound closes only the connection")
        {
            raw->inject_input(std::string(1025, 'x'));
            CHECK(error == "rpc.framing.header_too_large");
        }
        SECTION("configured body bound rejects an oversized declaration")
        {
            raw->inject_input("Content-Length: 3145729\r\n\r\n");
            CHECK(error == "rpc.framing.body_too_large");
        }
        CHECK(server->connection_count() == 0);
        CHECK(f.runtime->state() == RuntimeState::Serving);
        f.runtime->request_stop();
        return EXIT_SUCCESS;
    }) == EXIT_SUCCESS);
}

TEST_CASE("Configured RPC output budgets close oversized and overflowing connections", "[jobud][rpc][limits]")
{
    RuntimeFixture f;
    f.options.rpc_queued_output_bytes = f.options.rpc_body_limit_bytes + f.options.rpc_header_limit_bytes;
    f.create_runtime();
    REQUIRE(f.run([&] {
        auto* server = RuntimeTestAccess::rpc(*f.runtime);
        SECTION("an unbounded generic reply obeys the configured framing bound")
        {
            REQUIRE(server->register_method("test.large", [&](auto const&, auto const&) {
                return jb::rpc::MethodResult::success({.data = std::string(f.options.rpc_body_limit_bytes, 'x')});
            }));
            auto  device = std::make_unique<MemoryIODevice>();
            auto* raw    = device.get();
            device->open();
            REQUIRE(server->add_connection(std::move(device)));
            std::string error;
            server->connection_error.connect(f.runtime.get(),
                                             [&](jb::rpc::ConnectionId, Error const& value) { error = value.code; });
            auto frame = jb::rpc::frame_message(
                             serialize_json(jb::rpc::detail::encode_request(std::uint64_t{1}, "test.large")).value())
                             .value();
            raw->inject_input(frame);
            CHECK(error == "rpc.framing.body_too_large");
            CHECK(server->connection_count() == 0);
        }
        SECTION("unacknowledged replies exhaust the configured queue before its old default")
        {
            REQUIRE(server->register_method("test.large", [](auto const&, auto const&) {
                return jb::rpc::MethodResult::success({.data = std::string(700'000, 'x')});
            }));
            auto  device = std::make_unique<MemoryIODevice>();
            auto* raw    = device.get();
            device->open();
            device->set_auto_acknowledge_writes(false);
            REQUIRE(server->add_connection(std::move(device)));
            std::string error;
            server->connection_error.connect(f.runtime.get(),
                                             [&](jb::rpc::ConnectionId, Error const& value) { error = value.code; });
            auto frame = jb::rpc::frame_message(
                             serialize_json(jb::rpc::detail::encode_request(std::uint64_t{1}, "test.large")).value())
                             .value();
            raw->inject_input(frame);
            CHECK(error.empty());
            CHECK(raw->unacknowledged_bytes() > 700'000);
            raw->inject_input(frame);
            CHECK(error == "rpc.output_limit");
            CHECK(server->connection_count() == 0);
        }
        CHECK(f.runtime->state() == RuntimeState::Serving);
        f.runtime->request_stop();
        return EXIT_SUCCESS;
    }) == EXIT_SUCCESS);
}

TEST_CASE("Statistics response budgets include measured fields and preserve read admission", "[jobud][statistics][rpc]")
{
    RuntimeFixture fixture;
    fixture.create_runtime();
    auto result = fixture.run([&] {
        RuntimeRpcEndpoint endpoint{*RuntimeTestAccess::rpc(*fixture.runtime)};
        auto               request = JsonValue{.data = JsonValue::Object{}};
        auto               raw     = rpc_result(endpoint.call("system.stats", request));
        auto body = serialize_json(jb::rpc::detail::encode_success_response(jb::rpc::RequestId{std::uint64_t{1}}, raw));
        REQUIRE(body);

        // At the exact envelope size the expanded result fits; one byte less must return the stable limit error.
        for (auto limit : {body->size(), body->size() - 1U}) {
            auto options                      = jb::rpc::ServerOptions{};
            options.framing.max_body_bytes    = limit;
            options.response_limit_error_code = "jobu.response.too_large";
            jb::rpc::Server limited{options};
            REQUIRE(register_statistics_methods(limited,
                                                *RuntimeTestAccess::statistics(*fixture.runtime),
                                                *RuntimeTestAccess::management(*fixture.runtime)));
            RuntimeRpcEndpoint bounded{limited};
            auto               reply = bounded.call("system.stats", request);
            if (limit == body->size()) {
                CHECK(rpc_result(reply) == raw);
            }
            else {
                check_application_error(reply, "resource_exhausted", "jobu.response.too_large");
            }
        }
        CHECK(rpc_result(endpoint.call("system.stats", request)) == raw);
        CHECK(fixture.runtime->state() == RuntimeState::Serving);
        fixture.runtime->request_stop();
        return EXIT_SUCCESS;
    });
    CHECK(result == EXIT_SUCCESS);
}

TEST_CASE("Oversized raw history requests leave daemon reads available", "[jobud][history][rpc]")
{
    RuntimeFixture fixture;
    auto           scheduled = fixture.seed();
    fixture.create_runtime();

    auto result = fixture.run([&] {
        auto*              history    = RuntimeTestAccess::history(*fixture.runtime);
        auto               failures   = std::size_t{0};
        auto               connection = history->failed.connect(history, [&](Error const&) { ++failures; });
        RuntimeRpcEndpoint endpoint{*RuntimeTestAccess::rpc(*fixture.runtime)};

        auto const run_id    = scheduled.run.id.to_string();
        auto const valid_get = JsonValue{
            .data =
                JsonValue::Object{
                                  {"run_id", JsonValue{.data = run_id}},
                                  {"attempt_number", JsonValue{.data = std::uint64_t{1}}},
                                  },
        };
        auto const valid_output = JsonValue{
            .data =
                JsonValue::Object{
                                  {"run_id", JsonValue{.data = run_id}},
                                  {"attempt_number", JsonValue{.data = std::uint64_t{1}}},
                                  {"channel", JsonValue{.data = std::string{"stdout"}}},
                                  },
        };

        auto check_still_serving = [&](std::string_view method, JsonValue const& valid_params) {
            CHECK(failures == 0);
            CHECK(fixture.runtime->state() == RuntimeState::Serving);
            CHECK(rpc_result(endpoint.call("system.info", JsonValue{.data = JsonValue::Object{}})).is_object());
            CHECK(rpc_result(endpoint.call(method, valid_params)).is_object());
            CHECK(failures == 0);
            CHECK(fixture.runtime->state() == RuntimeState::Serving);
        };

        // These numbers bypass the typed request encoder and exercise the daemon's raw RPC boundary.
        for (auto number : {maximum_attempt_number + 1, std::numeric_limits<AttemptNumber>::max()}) {
            auto get_params = JsonValue{
                .data =
                    JsonValue::Object{
                                      {"run_id", JsonValue{.data = run_id}},
                                      {"attempt_number", JsonValue{.data = number}},
                                      },
            };
            auto rejected_get = endpoint.call("attempt.get", get_params);
            CHECK(rpc_error(rejected_get).code == static_cast<std::int64_t>(jb::rpc::ErrorCode::InvalidParams));
            CHECK_FALSE(rpc_error(rejected_get).data);
            check_still_serving("attempt.get", valid_get);

            auto output_params = JsonValue{
                .data =
                    JsonValue::Object{
                                      {"run_id", JsonValue{.data = run_id}},
                                      {"attempt_number", JsonValue{.data = number}},
                                      {"channel", JsonValue{.data = std::string{"stdout"}}},
                                      },
            };
            auto rejected_output = endpoint.call("attempt.output", output_params);
            CHECK(rpc_error(rejected_output).code == static_cast<std::int64_t>(jb::rpc::ErrorCode::InvalidParams));
            CHECK_FALSE(rpc_error(rejected_output).data);
            check_still_serving("attempt.output", valid_output);
        }

        connection.disconnect();
        fixture.runtime->request_stop();
        return EXIT_SUCCESS;
    });
    CHECK(result == EXIT_SUCCESS);
}

TEST_CASE("Fatal history RPC read closes all daemon admission before teardown", "[jobud][history][rpc]")
{
    RuntimeFixture fixture;
    fixture.create_runtime();
    auto result = fixture.run([&] {
        auto* history            = RuntimeTestAccess::history(*fixture.runtime);
        auto  observed           = false;
        auto  connection         = history->failed.connect(history, [&](Error const& error) {
            observed = true;
            check_safe_error(error, "db.corrupt");
            CHECK(fixture.runtime->state() == RuntimeState::Stopping);
            CHECK(RuntimeTestAccess::scheduler(*fixture.runtime)->state() == SchedulerState::Shutdown);
            CHECK(history->list_runs(RunQuery{}).error().code == "jobu.service.stopping");
            CHECK(RuntimeTestAccess::statistics(*fixture.runtime)
                      ->read(StatisticsRequest{}, StatisticsScope::System)
                      .error()
                      .code == "jobu.service.stopping");
        });
        fixture.faults->classify = [](std::string_view sql) -> std::string {
            return sql.starts_with("SELECT id AS run_id, job_id AS run_job_id") ? "history.list" : "other";
        };
        fixture.faults->faults.push_back({
            .at    = {.boundary = "history.list", .operation = DatabaseOperation::Execute},
            .error = {.category = ErrorCategory::Internal, .code = "db.corrupt", .message = "private-backend-marker"},
        });
        RuntimeRpcEndpoint endpoint{*RuntimeTestAccess::rpc(*fixture.runtime)};
        check_application_error(endpoint.call("run.list", JsonValue{.data = JsonValue::Object{}}),
                                "internal",
                                "db.corrupt");
        CHECK(observed);
        connection.disconnect();
        return EXIT_SUCCESS;
    });
    CHECK(result == EXIT_FAILURE);
    require_consumed_faults(*fixture.faults);
}

TEST_CASE("Daemon advertises the configured API version and serves cron preview controls", "[jobud][control][rpc]")
{
    SystemCronEngine engine;
    RuntimeFixture   fixture;
    fixture.create_runtime({}, &engine);
    auto result = fixture.run([&] {
        RuntimeRpcEndpoint endpoint{*RuntimeTestAccess::rpc(*fixture.runtime)};
        auto               info        = endpoint.call("system.info", JsonValue{.data = JsonValue::Object{}});
        auto const&        info_fields = rpc_result(info).as_object();
        auto const&        api         = info_fields.at("api_version").as_object();
        CHECK(api.at("major").as_uint() == jb::jobu::detail::rpc_api_version_major);
        CHECK(api.at("minor").as_uint() == jb::jobu::detail::rpc_api_version_minor);
        auto const& methods = info_fields.at("capabilities").as_array();
        for (auto const* name : {"job.run_now", "run.cancel", "schedule.validate", "schedule.next"}) {
            CHECK(std::ranges::count_if(methods,
                                        [name](JsonValue const& value) { return value.as_string() == name; }) == 1);
        }

        auto schedule   = CronScheduleInput{.expression = "@daily", .timezone = "Europe/Tallinn"};
        auto validation = schedule_validate_request_to_json(schedule);
        REQUIRE(validation);
        auto validated = endpoint.call("schedule.validate", *validation);
        CHECK(rpc_result(validated).as_object().at("valid").as_bool());

        auto next = schedule_next_request_to_json({
            .schedule = {.expression = "30 3 31 MAR *", .timezone = "Europe/Tallinn"},
            .after    = jb::jobu::parse_utc_timestamp("2024-03-30T00:00:00Z").value(),
            .count    = 1,
        });
        REQUIRE(next);
        auto preview     = endpoint.call("schedule.next", *next);
        auto occurrences = schedule_next_result_from_json(rpc_result(preview));
        REQUIRE(occurrences);
        REQUIRE(occurrences->size() == 1);
        CHECK(jb::jobu::format_utc_timestamp(occurrences->front()).value() == "2024-03-31T01:30:00.000000Z");

        auto cyclic = schedule_validate_request_to_json({.expression = "0 0 * * FRI-MON", .timezone = "UTC"});
        REQUIRE(cyclic);
        CHECK(rpc_result(endpoint.call("schedule.validate", *cyclic)).as_object().at("valid").as_bool());

        // The clock's range ends before year 9999 on platforms with nanosecond time points.
        auto last_time = UtcTimePoint::max();
        if (!format_utc_timestamp(last_time)) {
            auto last_wire_time = parse_utc_timestamp("9999-12-31T23:59:59Z");
            REQUIRE(last_wire_time);
            last_time = *last_wire_time;
        }
        auto at_limit = schedule_next_request_to_json({
            .schedule = {.expression = "* * * * *", .timezone = "UTC"},
            .after    = last_time,
            .count    = 1,
        });
        REQUIRE(at_limit);
        check_application_error(endpoint.call("schedule.next", *at_limit),
                                "resource_exhausted",
                                "jobu.schedule.out_of_range");

        auto bad_count                                       = *next;
        std::get<JsonValue::Object>(bad_count.data)["count"] = JsonValue{.data = std::uint64_t{0}};
        check_application_error(endpoint.call("schedule.next", bad_count),
                                "invalid_argument",
                                "jobu.schedule.invalid_count");
        auto bad_time = *next;
        std::get<JsonValue::Object>(bad_time.data)["after"] =
            JsonValue{.data = std::string{"2024-03-30T02:00:00+02:00"}};
        CHECK(rpc_error(endpoint.call("schedule.next", bad_time)).code ==
              static_cast<std::int64_t>(jb::rpc::ErrorCode::InvalidParams));

        auto bad_cron = schedule_validate_request_to_json({.expression = "* * *", .timezone = "UTC"});
        REQUIRE(bad_cron);
        check_application_error(endpoint.call("schedule.validate", *bad_cron),
                                "invalid_argument",
                                "jobu.schedule.invalid_expression");
        fixture.runtime->request_stop();
        return EXIT_SUCCESS;
    });
    CHECK(result == EXIT_SUCCESS);
}

TEST_CASE("Legacy public RPC views filter both runners without rewriting stored or replay documents",
          "[jobud][rpc][runner][legacy]")
{
    for (auto type : {JobType::Cli, JobType::Http}) {
        CAPTURE(type);
        RuntimeFixture fixture;
        fixture.time.set_utc(UtcTimePoint{1s});
        fixture.create_runtime();
        auto result = fixture.run([&] {
            auto&              registry = fixture.storage.registry;
            auto&              database = fixture.storage.database;
            RuntimeRpcEndpoint endpoint{*RuntimeTestAccess::rpc(*fixture.runtime)};

            auto queue_params = update_queue_request_to_json(
                {
                    .queue             = recovery_id(1),
                    .expected_revision = 1,
                    .defaults          = AttributeSet{{"cli.termination_grace", {.data = 3s}},
                                                      {"http.max_redirects", {.data = std::int64_t{9}}}}
            },
                registry);
            REQUIRE(queue_params);
            auto        queue_reply = endpoint.call("queue.update", *queue_params);
            auto const& defaults    = rpc_result(queue_reply).as_object().at("defaults").as_object();
            CHECK(defaults.contains("cli.termination_grace"));
            CHECK(defaults.contains("http.max_redirects"));

            auto payload =
                JsonValue{.data = type == JobType::Cli
                                    ? JsonValue::Object{{"command", {.data = std::string{"/bin/true"}}}}
                                    : JsonValue::Object{{"url", {.data = std::string{"http://127.0.0.1/legacy"}}}}};
            auto create_params = create_job_request_to_json({.queue           = recovery_id(1),
                                                             .type            = type,
                                                             .schedule        = OnceSchedule{UtcTimePoint{180s}},
                                                             .attributes      = {{"job.timeout", {.data = 42s}}},
                                                             .payload         = payload,
                                                             .idempotency_key = "legacy-create"},
                                                            registry);
            REQUIRE(create_params);
            auto created_reply = endpoint.call("job.create", *create_params);
            check_runner_view(rpc_result(created_reply), registry, type);
            auto created = job_from_json(rpc_result(created_reply), registry);
            REQUIRE(created);

            // Model pre-applicability rows and an old accepted create result. Later defaults are omitted only
            // from persisted attribute documents; repository reads must restore them in memory without a write.
            auto mixed = materialize_attributes(registry,
                                                {
            },
                                                {},
                                                {{"job.timeout", {.data = 42s}}});
            REQUIRE(mixed);
            auto document = detail::encode_attribute_document(registry,
                                                              *mixed,
                                                              AttributeScope::Job,
                                                              detail::AttributeDocumentMode::Materialized);
            REQUIRE(document);
            auto& values = std::get<JsonValue::Object>(std::get<JsonValue::Object>(document->data).at("values").data);
            REQUIRE(values.erase("retry.jitter") == 1U);
            REQUIRE(values.erase("retry.multiplier") == 1U);
            auto stored = serialize_json(*document);
            REQUIRE(stored);
            for (auto const* sql : {"UPDATE jobu_jobs SET attributes_json = :document",
                                    "UPDATE jobu_runs SET attributes_json = :document"}) {
                jb::db::Query query{database};
                REQUIRE(query.prepare(sql));
                REQUIRE(query.bind_value(":document", *stored));
                REQUIRE(query.exec());
            }
            created->attributes  = *mixed;
            auto replay_document = detail::encode_job_idempotency_result(*created, registry);
            REQUIRE(replay_document);
            {
                jb::db::Query query{database};
                REQUIRE(
                    query.prepare("UPDATE jobu_idempotency SET result_json = :document WHERE method = 'job.create'"));
                REQUIRE(query.bind_value(":document", *replay_document));
                REQUIRE(query.exec());
                REQUIRE(query.num_rows_affected() == 1);
            }

            detail::RunRepository runs{database, registry};
            auto                  scheduled = runs.find_schedule_owned(created->id);
            REQUIRE(scheduled);
            REQUIRE(*scheduled);
            CHECK((**scheduled).attributes.size() == 21U);
            auto job_id = job_id_to_json(created->id);
            auto run_id = run_get_request_to_json((**scheduled).id);
            REQUIRE(job_id);
            REQUIRE(run_id);

            auto before = legacy_documents(database);
            check_runner_view(rpc_result(endpoint.call("job.get", *job_id)), registry, type);
            auto        listed = endpoint.call("job.list", JsonValue{.data = JsonValue::Object{}});
            auto const& items  = rpc_result(listed).as_object().at("items").as_array();
            REQUIRE(items.size() == 1U);
            check_runner_view(items.front(), registry, type);
            check_runner_view(rpc_result(endpoint.call("run.get", *run_id)), registry, type);
            auto replay = endpoint.call("job.create", *create_params);
            check_runner_view(rpc_result(replay), registry, type);
            CHECK(rpc_result(replay).as_object().at("id").as_string() == created->id.to_string());
            CHECK(legacy_documents(database) == before);

            check_runner_view(rpc_result(endpoint.call("job.suspend", *job_id)), registry, type);
            check_runner_view(rpc_result(endpoint.call("job.resume", *job_id)), registry, type);
            auto run_now_params = run_now_request_to_json({.job_id = created->id, .idempotency_key = "legacy-run"});
            REQUIRE(run_now_params);
            auto manual_reply = endpoint.call("job.run_now", *run_now_params);
            check_runner_view(rpc_result(manual_reply), registry, type);
            auto manual = run_details_from_json(rpc_result(manual_reply), registry);
            REQUIRE(manual);

            // Run Now's private result keeps the original mixed snapshot even though its public result is filtered.
            before = legacy_documents(database);
            CHECK(rpc_result(endpoint.call("job.run_now", *run_now_params)) == rpc_result(manual_reply));
            CHECK(legacy_documents(database) == before);
            auto cancel = cancel_run_request_to_json(manual->id);
            REQUIRE(cancel);
            auto cancelled = endpoint.call("run.cancel", *cancel);
            check_runner_view(rpc_result(cancelled).as_object().at("run"), registry, type);
            before = legacy_documents(database);
            CHECK(rpc_result(endpoint.call("job.run_now", *run_now_params)) == rpc_result(manual_reply));
            CHECK(legacy_documents(database) == before);

            auto update_params = update_job_request_to_json(
                {.job_id = created->id, .expected_revision = manual->job_revision, .name = "normalized"},
                registry);
            REQUIRE(update_params);
            auto updated_reply = endpoint.call("job.update", *update_params);
            check_runner_view(rpc_result(updated_reply), registry, type);
            auto updated = job_from_json(rpc_result(updated_reply), registry);
            REQUIRE(updated);
            auto target = RuntimeTestAccess::management(*fixture.runtime)->create_queue({.name = "destination"});
            REQUIRE(target);
            auto suspended_reply = endpoint.call("job.suspend", *job_id);
            auto suspended       = job_from_json(rpc_result(suspended_reply), registry);
            REQUIRE(suspended);
            auto move_params = move_job_request_to_json(
                {.job_id = created->id, .expected_revision = suspended->revision, .target_queue = target->id});
            REQUIRE(move_params);
            check_runner_view(rpc_result(endpoint.call("job.move", *move_params)), registry, type);
            // A later definition revision cannot replace the original create/Run Now acceptance.
            before = legacy_documents(database);
            CHECK(rpc_result(endpoint.call("job.create", *create_params)) == rpc_result(replay));
            CHECK(rpc_result(endpoint.call("job.run_now", *run_now_params)) == rpc_result(manual_reply));
            CHECK(legacy_documents(database) == before);
            auto retained = runs.find_by_id(manual->id);
            REQUIRE(retained);
            REQUIRE(*retained);
            CHECK((**retained).attributes.size() == 21U);

            fixture.runtime->request_stop();
            return EXIT_SUCCESS;
        });
        CHECK(result == EXIT_SUCCESS);
    }
}

TEST_CASE("Legacy run and attempt history stays readable after its job is deleted", "[jobud][rpc][runner][legacy]")
{
    for (auto type : {JobType::Cli, JobType::Http}) {
        CAPTURE(type);
        RuntimeFixture fixture;
        auto           job                    = fixture.storage.make_job(recovery_id(11), recovery_id(1), type);
        job.state                             = JobState::Succeeded;
        job.attributes.at("job.timeout").data = 42s;
        auto historical                       = fixture.storage.make_run(recovery_id(101), job, RunState::Succeeded);
        fixture.storage.insert_job(job);
        fixture.storage.insert_run(historical);
        fixture.create_runtime();

        auto result = fixture.run([&] {
            RuntimeRpcEndpoint endpoint{*RuntimeTestAccess::rpc(*fixture.runtime)};
            auto               params = run_get_request_to_json(historical.run.id);
            REQUIRE(params);
            auto before = legacy_documents(fixture.storage.database);
            auto reply  = endpoint.call("run.get", *params);
            check_runner_view(rpc_result(reply), fixture.storage.registry, type);
            auto run = run_details_from_json(rpc_result(reply), fixture.storage.registry);
            REQUIRE(run);
            CHECK(run->state == RunState::Succeeded);

            auto attempt_params = attempt_get_request_to_json({.run_id = run->id, .attempt_number = 1});
            REQUIRE(attempt_params);
            auto attempt_reply = endpoint.call("attempt.get", *attempt_params);
            CHECK_FALSE(rpc_result(attempt_reply).as_object().contains("attributes"));
            auto attempt = attempt_details_from_json(rpc_result(attempt_reply));
            REQUIRE(attempt);
            CHECK(attempt->outcome == AttemptOutcome::Succeeded);
            auto list_params = attempt_list_request_to_json(AttemptQuery{.run_id = run->id});
            REQUIRE(list_params);
            auto attempts = attempt_page_from_json(rpc_result(endpoint.call("attempt.list", *list_params)));
            REQUIRE(attempts);
            REQUIRE(attempts->items.size() == 1U);
            CHECK(attempts->items.front().attempt_number == 1);
            CHECK(legacy_documents(fixture.storage.database) == before);

            auto deletion = delete_job_request_to_json({.job_id = job.id, .expected_revision = job.revision});
            REQUIRE(deletion);
            CHECK(rpc_result(endpoint.call("job.delete", *deletion)).is_null());
            before = legacy_documents(fixture.storage.database);
            CHECK(rpc_result(endpoint.call("run.get", *params)) == rpc_result(reply));
            CHECK(rpc_result(endpoint.call("attempt.get", *attempt_params)) == rpc_result(attempt_reply));
            CHECK(legacy_documents(fixture.storage.database) == before);
            fixture.storage.require_run(historical);
            fixture.runtime->request_stop();
            return EXIT_SUCCESS;
        });
        CHECK(result == EXIT_SUCCESS);
    }
}

TEST_CASE("Run Now RPC replays its original view and pending cancellation commits", "[jobud][control][rpc]")
{
    RuntimeFixture fixture;
    fixture.time.set_utc(UtcTimePoint{1s});
    auto scheduled = fixture.seed();
    fixture.create_runtime();
    auto result = fixture.run([&] {
        RuntimeRpcEndpoint endpoint{*RuntimeTestAccess::rpc(*fixture.runtime)};
        auto params = run_now_request_to_json({.job_id = scheduled.run.job_id, .idempotency_key = "same"});
        REQUIRE(params);
        auto first  = endpoint.call("job.run_now", *params);
        auto manual = run_details_from_json(rpc_result(first), fixture.storage.registry);
        REQUIRE(manual);
        CHECK(manual->origin == RunOrigin::Manual);
        CHECK_FALSE(manual->schedule_owned);
        CHECK(manual->state == RunState::Scheduled);
        CHECK(manual->payload == scheduled.run.payload);
        CHECK(rpc_result(endpoint.call("job.run_now", *params)) == rpc_result(first));

        auto without_key = run_now_request_to_json({.job_id = scheduled.run.job_id});
        REQUIRE(without_key);
        check_application_error(endpoint.call("job.run_now", *without_key), "conflict", "jobu.run.manual_conflict");

        auto cancel = cancel_run_request_to_json(manual->id);
        REQUIRE(cancel);
        auto cancellation =
            cancel_run_result_from_json(rpc_result(endpoint.call("run.cancel", *cancel)), fixture.storage.registry);
        REQUIRE(cancellation);
        CHECK(cancellation->disposition == CancelDisposition::Completed);
        CHECK(cancellation->run.state == RunState::Cancelled);
        check_application_error(endpoint.call("run.cancel", *cancel), "conflict", "jobu.run.state_conflict");
        CHECK(rpc_result(endpoint.call("job.run_now", *params)) == rpc_result(first));

        fixture.storage.require_run(scheduled);
        fixture.runtime->request_stop();
        return EXIT_SUCCESS;
    });
    CHECK(result == EXIT_SUCCESS);
}

TEST_CASE("Oversized Run Now replies keep the committed idempotency result", "[jobud][control][rpc]")
{
    RuntimeFixture fixture;
    fixture.time.set_utc(UtcTimePoint{1s});
    auto scheduled = fixture.seed();
    fixture.create_runtime();
    auto result = fixture.run([&] {
        auto options                      = jb::rpc::ServerOptions{};
        options.framing.max_body_bytes    = 200;
        options.response_limit_error_code = "jobu.response.too_large";
        jb::rpc::Server limited{options};
        REQUIRE(register_control_methods(limited,
                                         *RuntimeTestAccess::management(*fixture.runtime),
                                         *RuntimeTestAccess::scheduler(*fixture.runtime),
                                         fixture.cron,
                                         fixture.storage.registry));
        RuntimeRpcEndpoint endpoint{limited};
        auto               request = RunNowRequest{.job_id = scheduled.run.job_id, .idempotency_key = "oversized"};
        auto               params  = run_now_request_to_json(request);
        REQUIRE(params);
        check_application_error(endpoint.call("job.run_now", *params), "resource_exhausted", "jobu.response.too_large");

        auto replay = RuntimeTestAccess::management(*fixture.runtime)->run_now(request);
        REQUIRE(replay);
        CHECK(replay->origin == RunOrigin::Manual);
        check_application_error(endpoint.call("job.run_now", *params), "resource_exhausted", "jobu.response.too_large");
        fixture.storage.require_run(scheduled);
        fixture.runtime->request_stop();
        return EXIT_SUCCESS;
    });
    CHECK(result == EXIT_SUCCESS);
}

TEST_CASE("Active run cancellation RPC remains requested until its completion commits", "[jobud][control][rpc]")
{
    RuntimeFixture fixture;
    auto           seeded = fixture.seed();
    fixture.create_runtime();
    auto result = fixture.run([&] {
        RuntimeRpcEndpoint endpoint{*RuntimeTestAccess::rpc(*fixture.runtime)};
        auto               params = cancel_run_request_to_json(seeded.run.id);
        REQUIRE(params);
        auto reply =
            cancel_run_result_from_json(rpc_result(endpoint.call("run.cancel", *params)), fixture.storage.registry);
        REQUIRE(reply);
        CHECK(reply->disposition == CancelDisposition::Requested);
        CHECK(reply->run.state == RunState::Running);
        fixture.require_running(seeded);

        fixture.record.completions.front()(success(fixture.record.starts.front().key));
        detail::RunRepository runs{fixture.storage.database, fixture.storage.registry};
        auto                  completed = runs.find_by_id(seeded.run.id);
        REQUIRE(completed);
        REQUIRE(*completed);
        CHECK((*completed)->state == RunState::Cancelled);
        check_application_error(endpoint.call("run.cancel", *params), "conflict", "jobu.run.state_conflict");
        fixture.runtime->request_stop();
        return EXIT_SUCCESS;
    });
    CHECK(result == EXIT_SUCCESS);
}

TEST_CASE("Cancellation RPC closes daemon admission after poisoned rollback", "[jobud][control][rpc]")
{
    using Operation = DatabaseOperation;
    using Phase     = DatabaseFaultPhase;
    RuntimeFixture fixture;
    fixture.time.set_utc(UtcTimePoint{1s});
    auto pending = fixture.seed();
    fixture.create_runtime();
    auto result = fixture.run([&] {
        fixture.faults->faults.push_back({
            .at    = {.boundary = "cancellation.run", .operation = Operation::Execute, .phase = Phase::AfterSuccess},
            .error = fault_error(),
        });
        fixture.faults->faults.push_back({
            .at    = {.boundary = "connection", .operation = Operation::Rollback, .phase = Phase::Before},
            .error = fault_error("db.rollback_failed"),
        });
        RuntimeRpcEndpoint endpoint{*RuntimeTestAccess::rpc(*fixture.runtime)};
        auto               params = cancel_run_request_to_json(pending.run.id);
        REQUIRE(params);
        check_application_error(endpoint.call("run.cancel", *params), "io", "db.io");
        CHECK(fixture.storage.database.is_poisoned());
        CHECK(fixture.runtime->state() == RuntimeState::Stopping);
        CHECK(RuntimeTestAccess::scheduler(*fixture.runtime)->state() == SchedulerState::Failed);
        check_application_error(endpoint.call("run.cancel", *params), "unavailable", "jobu.scheduler.stopping");
        return EXIT_SUCCESS;
    });
    CHECK(result == EXIT_FAILURE);
    require_consumed_faults(*fixture.faults);
}

TEST_CASE("Daemon secret lookup failure closes admission before retained completions can persist")
{
    RuntimeFixture fixture;
    fixture.options.cli_concurrency = 2;
    auto seeded                     = fixture.seed();
    fixture.create_runtime();
    auto result = fixture.run([&] {
        auto* scheduler  = RuntimeTestAccess::scheduler(*fixture.runtime);
        auto* secrets    = RuntimeTestAccess::secrets(*fixture.runtime);
        auto* management = RuntimeTestAccess::management(*fixture.runtime);
        auto  value      = as_bytes("runtime-secret-sentinel");
        REQUIRE(secrets->set({
            .name  = "token",
            .value = ByteBuffer{value.begin(), value.end()}
        }));
        auto payload = parse_json(R"({"command":"/bin/tool","arguments":[{"secret":"token"}]})");
        REQUIRE(payload);
        REQUIRE(management->create_job(
            {.queue = recovery_id(1), .schedule = OnceSchedule{fixture.time.utc_now()}, .payload = *payload}));
        bool observed   = false;
        auto connection = scheduler->failed.connect(scheduler, [&](Error const& error) {
            observed = true;
            check_safe_error(error, "db.io");
            CHECK(error.detail == "operation=dispatch reason=state_operation_failed");
            CHECK(fixture.runtime->state() == RuntimeState::Stopping);
            CHECK(scheduler->state() == SchedulerState::Failed);
            CHECK(fixture.record.destruction.empty());
            auto const calls = fixture.faults->calls.size();
            fixture.record.completions.front()(success(fixture.record.starts.front().key));
            auto queue = management->create_queue({.name = "late"});
            REQUIRE_FALSE(queue);
            CHECK(queue.error().code == "jobu.service.stopping");
            auto secret = secrets->set({.name = "late"});
            REQUIRE_FALSE(secret);
            CHECK(secret.error().code == "jobu.service.stopping");
            CHECK(fixture.faults->calls.size() == calls);
        });
        fixture.faults->faults.push_back({
            .at    = {.boundary = "dispatch.secret", .operation = DatabaseOperation::Fetch},
            .error = fault_error(),
        });
        static_cast<void>(fixture.loop.loop->process_events(EventFlag::All));
        REQUIRE(observed);
        CHECK(fixture.record.starts.size() == 1);
        connection.disconnect();
        return EXIT_SUCCESS;
    });
    CHECK(result == EXIT_FAILURE);
    require_consumed_faults(*fixture.faults);
    fixture.runtime.reset();
    fixture.storage.reopen();
    fixture.require_running(seeded);
}

TEST_CASE("Daemon resolves recovered templates through its database provider")
{
    RuntimeFixture fixture;
    auto           job     = fixture.storage.make_job(recovery_id(11), recovery_id(1));
    auto           payload = parse_json(R"({"command":"/bin/tool","environment":{"TOKEN":{"secret":"token"}}})");
    REQUIRE(payload);
    job.payload = *payload;
    fixture.storage.insert_job(job);
    auto run = fixture.storage.make_run(recovery_id(101), job);
    fixture.storage.insert_run(run);
    fixture.create_runtime();
    // Recovery sees the original reference even though the secret is absent. Install its value only once Serving;
    // the first dispatch must record a safe failure rather than preventing daemon startup.
    auto result = fixture.run([&] {
        CHECK(fixture.runtime->state() == RuntimeState::Serving);
        CHECK(fixture.record.starts.empty());
        detail::RunRepository runs{fixture.storage.database, fixture.storage.registry};
        auto                  stored = runs.find_by_id(run.run.id);
        REQUIRE(stored);
        REQUIRE(stored->has_value());
        CHECK(stored->value().state == RunState::Failed);
        CHECK(stored->value().payload == *payload);
        REQUIRE(stored->value().result);
        CHECK(stored->value().result->as_object().at("error_code").as_string() == "jobu.secret.not_found");

        auto bytes = as_bytes("runtime-secret-sentinel");
        REQUIRE(RuntimeTestAccess::secrets(*fixture.runtime)
                    ->set({
                        .name  = "token",
                        .value = ByteBuffer{bytes.begin(), bytes.end()}
        }));
        REQUIRE(
            RuntimeTestAccess::management(*fixture.runtime)
                ->create_job(
                    {.queue = recovery_id(1), .schedule = OnceSchedule{fixture.time.utc_now()}, .payload = *payload}));
        static_cast<void>(fixture.loop.loop->process_events(EventFlag::All));
        REQUIRE(fixture.record.starts.size() == 1);
        CHECK(fixture.record.starts.front().payload.as_object().at("environment").as_object().at("TOKEN").as_string() ==
              "runtime-secret-sentinel");
        fixture.runtime->request_stop();
        return EXIT_SUCCESS;
    });
    CHECK(result == EXIT_SUCCESS);
}

TEST_CASE("Configured timezone and daemon attributes reach management and schedule RPCs", "[jobud][defaults][rpc]")
{
    SystemCronEngine engine;
    RuntimeFixture   fixture;
    fixture.options.default_timezone = "Europe/Tallinn";
    fixture.options.daemon_defaults  = {
        {"retry.max_attempts", {.data = std::int64_t{2}}},
    };
    fixture.create_runtime({}, &engine);
    CHECK(fixture.run([&] {
        RuntimeRpcEndpoint endpoint{*RuntimeTestAccess::rpc(*fixture.runtime)};
        auto const         after    = fixture.time.utc_now();
        auto const         expected = engine.next_after({.expression = "@daily", .timezone = "Europe/Tallinn"}, after);
        REQUIRE(expected);
        auto omitted     = ScheduleNextRequest{.schedule = {.expression = "@daily"}, .after = after, .count = 1};
        auto preview     = endpoint.call("schedule.next", schedule_next_request_to_json(omitted).value());
        auto occurrences = schedule_next_result_from_json(rpc_result(preview));
        REQUIRE(occurrences);
        CHECK(occurrences->front() == *expected);
        auto validation =
            endpoint.call("schedule.validate", schedule_validate_request_to_json({.expression = "@daily"}).value());
        CHECK(rpc_result(validation).as_object().at("valid").as_bool());

        auto request = CreateJobRequest{
            .queue    = recovery_id(1),
            .schedule = CronScheduleInput{.expression = "@daily"},
            .payload  = JsonValue{.data = JsonValue::Object{{"command", JsonValue{.data = std::string{"/true"}}}}}};
        auto created = job_from_json(
            rpc_result(
                endpoint.call("job.create", create_job_request_to_json(request, fixture.storage.registry).value())),
            fixture.storage.registry);
        REQUIRE(created);
        CHECK(std::get<CronSchedule>(created->schedule).timezone == "Europe/Tallinn");
        CHECK(std::get<std::int64_t>(created->attributes.at("retry.max_attempts").data) == 2);
        jb::jobu::detail::RunRepository runs{fixture.storage.database, fixture.storage.registry};
        auto                            run = runs.find_schedule_owned(created->id);
        REQUIRE(run);
        REQUIRE(run->has_value());
        CHECK((**run).planned_at == occurrences->front());
        CHECK(std::get<std::int64_t>((**run).attributes.at("retry.max_attempts").data) == 2);

        auto explicit_utc              = omitted;
        explicit_utc.schedule.timezone = "UTC";
        auto utc_preview               = schedule_next_result_from_json(
            rpc_result(endpoint.call("schedule.next", schedule_next_request_to_json(explicit_utc).value())));
        REQUIRE(utc_preview);
        CHECK(utc_preview->front() == engine.next_after({.expression = "@daily", .timezone = "UTC"}, after).value());
        CHECK(utc_preview->front() != occurrences->front());

        auto updated = RuntimeTestAccess::management(*fixture.runtime)
                           ->update_job({
                               .job_id            = created->id,
                               .expected_revision = 1,
                               .schedule          = CronScheduleInput{.expression = "@daily", .timezone = "UTC"}
        });
        REQUIRE(updated);
        CHECK(std::get<CronSchedule>(updated->schedule).timezone == "UTC");
        auto replacement = UpdateJobRequest{.job_id            = created->id,
                                            .expected_revision = 2,
                                            .schedule          = CronScheduleInput{.expression = "@daily"}};
        auto replaced    = job_from_json(
            rpc_result(
                endpoint.call("job.update", update_job_request_to_json(replacement, fixture.storage.registry).value())),
            fixture.storage.registry);
        REQUIRE(replaced);
        CHECK(std::get<CronSchedule>(replaced->schedule).timezone == "Europe/Tallinn");
        auto replaced_run = runs.find_schedule_owned(created->id);
        REQUIRE(replaced_run);
        REQUIRE(replaced_run->has_value());
        CHECK((**replaced_run).planned_at == occurrences->front());

        auto invalid = schedule_validate_request_to_json({.expression = "@daily", .timezone = "Missing/Zone"});
        REQUIRE(invalid);
        check_application_error(endpoint.call("schedule.validate", *invalid),
                                "invalid_argument",
                                "jobu.schedule.invalid_timezone");
        explicit_utc.schedule.timezone = "Missing/Zone";
        check_application_error(endpoint.call("schedule.next", schedule_next_request_to_json(explicit_utc).value()),
                                "invalid_argument",
                                "jobu.schedule.invalid_timezone");
        std::get<CronScheduleInput>(request.schedule).timezone = "Missing/Zone";
        check_application_error(
            endpoint.call("job.create", create_job_request_to_json(request, fixture.storage.registry).value()),
            "invalid_argument",
            "jobu.schedule.invalid_timezone");
        std::get<CronScheduleInput>(*replacement.schedule).timezone = "Missing/Zone";
        replacement.expected_revision                               = 3;
        check_application_error(
            endpoint.call("job.update", update_job_request_to_json(replacement, fixture.storage.registry).value()),
            "invalid_argument",
            "jobu.schedule.invalid_timezone");
        fixture.runtime->request_stop();
        return EXIT_SUCCESS;
    }) == EXIT_SUCCESS);
}

TEST_CASE("Daemon execution subscriptions precede first dispatch and retain only safe diagnostics",
          "[jobud][logging][execution]")
{
    auto const          level = GENERATE(LogLevel::Info, LogLevel::Debug1, LogLevel::Debug2, LogLevel::Debug3);
    OperationalLogGuard logs;
    logs.capture->set_level(level);
    RuntimeFixture f;
    auto           job = f.storage.make_job(recovery_id(11), recovery_id(1));
    auto payload = parse_json(R"({"command":"/stage942-private-command","arguments":["stage942-private-argument"],
        "environment":{"TOKEN":"stage942-private-environment"}})");
    REQUIRE(payload);
    job.payload                              = *payload;
    job.attributes.at("output.capture").data = std::string{"always"};
    f.storage.insert_job(job);
    auto run = f.storage.make_run(recovery_id(101), job);
    f.storage.insert_run(run);
    f.create_runtime();
    f.record.on_start = [&] {
        // The executor hook runs before acceptance. Its return is the start-notification boundary.
        CHECK(execution_records(*logs.capture).empty());
    };
    REQUIRE(f.run([&] {
        auto records = logs.capture->records();
        REQUIRE(records.back().event == "jobud.ready");
        if (level >= LogLevel::Debug1) {
            REQUIRE(records.size() >= 3);
            CHECK(records[records.size() - 2].event == "jobud.attempt.started");
        }
        f.time.set_monotonic(TimePoint{125ms});
        f.time.set_utc(UtcTimePoint{999s});
        auto completed   = success(f.record.starts.front().key);
        completed.result = {
            .data = JsonValue::Object{
                                      {"exit_code", {.data = std::int64_t{37}}},
                                      {"message", {.data = std::string{"stage942-private-message"}}},
                                      {"error_code", {.data = std::string{"stage942-private-error"}}},
                                      }
        };
        auto const output = as_bytes("stage942-private-output");
        completed.output  = AttemptOutput{
            .primary =
                AttemptOutputChannel{.bytes = ByteBuffer{output.begin(), output.end()}, .total_bytes = output.size()}
        };
        f.record.completions.front()(std::move(completed));
        f.runtime->request_stop();
        return EXIT_SUCCESS;
    }) == EXIT_SUCCESS);
    f.runtime.reset();

    auto const records = execution_records(*logs.capture);
    if (level == LogLevel::Info) {
        CHECK(records.empty());
    }
    else {
        REQUIRE(records.size() == 3);
        CHECK(records[0].event == "jobud.attempt.started");
        CHECK(records[1].event == "jobud.attempt.succeeded");
        CHECK(records[2].event == "jobud.run.succeeded");
        CHECK(records[1].fields.at("exit_code").as_int() == 37);
        CHECK(records[1].fields.at("elapsed_ms").as_int() == 125);
        CHECK(records[1].fields.at("completed_at").as_string() == "1970-01-01T00:16:39.000000Z");
        for (auto const& record : records) {
            CHECK(record.fields.at("run_id").as_string() == run.run.id.to_string());
            CHECK(record.level == LogLevel::Debug1);
        }
    }
    for (auto const& record : logs.capture->records()) {
        auto fields = serialize_json({.data = record.fields});
        REQUIRE(fields);
        CHECK(fields->find("stage942-private-") == std::string::npos);
        CHECK(record.message.find("stage942-private-") == std::string::npos);
    }
}

TEST_CASE("Daemon retry logs preserve committed deadline mode and terminal severity", "[jobud][logging][execution]")
{
    auto const          mode      = GENERATE(std::string{"blocking"}, std::string{"reschedule"});
    auto const          exhausted = GENERATE(false, true);
    OperationalLogGuard logs;
    RuntimeFixture      f;
    auto                job                       = f.storage.make_job(recovery_id(11), recovery_id(1));
    job.attributes.at("retry.mode").data          = mode;
    job.attributes.at("retry.max_attempts").data  = std::int64_t{2};
    job.attributes.at("retry.initial_delay").data = Duration::zero();
    job.attributes.at("retry.max_delay").data     = Duration::zero();
    f.storage.insert_job(job);
    auto run = f.storage.make_run(recovery_id(101), job);
    f.storage.insert_run(run);
    f.create_runtime();
    REQUIRE(f.run([&] {
        auto const due = f.time.utc_now() + 5s + 123us;
        auto       failed =
            AttemptCompletion{.key                 = f.record.starts.front().key,
                              .outcome             = AttemptOutcome::Failed,
                              .failure_disposition = FailureDisposition::Retryable,
                              .retry_not_before    = due,
                              .result = {.data = JsonValue::Object{{"exit_code", {.data = std::int64_t{7}}}}}};
        f.record.completions.front()(std::move(failed));
        auto records = execution_records(*logs.capture);
        REQUIRE(records.size() == 3);
        CHECK(records[1].event == "jobud.attempt.failed");
        CHECK(records[1].level == LogLevel::Debug1);
        CHECK(records[2].event == "jobud.run.retry_scheduled");
        CHECK(records[2].fields.at("retry_mode").as_string() == mode);
        CHECK(records[2].fields.at("runnable_at").as_string() == "1970-01-01T00:02:05.000123Z");
        CHECK(records[2].fields.at("next_attempt").as_uint() == 2);

        f.time.set_utc(due);
        RuntimeTestAccess::scheduler(*f.runtime)->request_rescan();
        static_cast<void>(f.loop.loop->process_events(EventFlag::All));
        REQUIRE(f.record.starts.size() == 2);
        auto completed = success(f.record.starts.back().key);
        if (exhausted) {
            completed.outcome             = AttemptOutcome::Failed;
            completed.failure_disposition = FailureDisposition::Retryable;
        }
        f.record.completions.back()(std::move(completed));
        records = execution_records(*logs.capture);
        REQUIRE(records.size() == 6);
        CHECK(records[3].event == "jobud.attempt.started");
        CHECK(records[3].fields.at("attempt_number").as_uint() == 2);
        CHECK(records[4].event == (exhausted ? "jobud.attempt.failed" : "jobud.attempt.succeeded"));
        CHECK(records[4].level == LogLevel::Debug1);
        CHECK(records[5].event == (exhausted ? "jobud.run.failed" : "jobud.run.succeeded"));
        CHECK(records[5].level == (exhausted ? LogLevel::Warning : LogLevel::Debug1));
        f.runtime->request_stop();
        return EXIT_SUCCESS;
    }) == EXIT_SUCCESS);
}

TEST_CASE("Daemon logs immediate failures without announcing an accepted attempt", "[jobud][logging][execution]")
{
    auto const          rejected = GENERATE(false, true);
    OperationalLogGuard logs;
    RuntimeFixture      f;
    auto                job = f.storage.make_job(recovery_id(11), recovery_id(1));
    if (!rejected) {
        auto payload = parse_json(R"({"command":"/bin/tool","arguments":[{"secret":"missing"}]})");
        REQUIRE(payload);
        job.payload = *payload;
    }
    f.storage.insert_job(job);
    auto run = f.storage.make_run(recovery_id(101), job);
    f.storage.insert_run(run);
    f.record.reject_start = rejected;
    f.create_runtime();
    REQUIRE(f.run([&] {
        auto const records = execution_records(*logs.capture);
        REQUIRE(records.size() == 2);
        CHECK(records[0].event == "jobud.attempt.failed");
        CHECK(records[0].fields.at("start_phase").as_string() ==
              (rejected ? "executor_rejected" : "preparation_failed"));
        CHECK_FALSE(records[0].fields.contains("elapsed_ms"));
        CHECK(records[1].event == "jobud.run.failed");
        CHECK(records[1].level == LogLevel::Warning);
        f.runtime->request_stop();
        return EXIT_SUCCESS;
    }) == EXIT_SUCCESS);
}

TEST_CASE("Daemon logs pending cancellation separately from normalized active completion",
          "[jobud][logging][execution]")
{
    auto const          pending = GENERATE(false, true);
    OperationalLogGuard logs;
    RuntimeFixture      f;
    if (pending) {
        f.time.set_utc(UtcTimePoint{1s});
    }
    auto seeded = f.seed();
    f.create_runtime();
    REQUIRE(f.run([&] {
        auto cancelled = RuntimeTestAccess::scheduler(*f.runtime)->cancel_run(seeded.run.id);
        REQUIRE(cancelled);
        CHECK(cancelled->disposition == (pending ? CancelDisposition::Completed : CancelDisposition::Requested));
        if (!pending) {
            REQUIRE(execution_records(*logs.capture).size() == 1);
            f.record.completions.front()(success(f.record.starts.front().key));
        }
        auto const records = execution_records(*logs.capture);
        REQUIRE(records.size() == (pending ? 1U : 3U));
        CHECK(records.back().event == "jobud.run.cancelled");
        CHECK(records.back().fields.contains("completing_attempt") == !pending);
        if (!pending) {
            CHECK(records[1].event == "jobud.attempt.cancelled");
            CHECK_FALSE(records[1].fields.contains("exit_code"));
        }
        f.runtime->request_stop();
        return EXIT_SUCCESS;
    }) == EXIT_SUCCESS);
}

TEST_CASE("Daemon suppresses execution completion logs across unconfirmed commits and shutdown",
          "[jobud][logging][execution]")
{
    auto const          boundary = GENERATE(0, 1, 2);
    OperationalLogGuard logs;
    RuntimeFixture      f;
    f.seed();
    f.create_runtime();
    auto result = f.run([&] {
        if (boundary == 2) {
            // Runner teardown deliberately replays a retained callback after the runtime gates persistence.
            f.runtime->request_stop();
        }
        else {
            f.faults->faults.push_back({
                .at    = {.boundary  = "connection",
                          .operation = DatabaseOperation::Commit,
                          .phase     = boundary == 0 ? DatabaseFaultPhase::Before : DatabaseFaultPhase::AfterSuccess},
                .error = fault_error(),
            });
        }
        f.record.completions.front()(success(f.record.starts.front().key));
        return EXIT_SUCCESS;
    });
    CHECK(result == (boundary == 2 ? EXIT_SUCCESS : EXIT_FAILURE));
    if (boundary != 2) {
        require_consumed_faults(*f.faults);
    }
    f.runtime.reset();
    auto const records = execution_records(*logs.capture);
    REQUIRE(records.size() == 1);
    CHECK(records[0].event == "jobud.attempt.started");
}

TEST_CASE("Daemon empty recovery is visible only at DEBUG2 before readiness", "[jobud][logging]")
{
    auto const          level = GENERATE(LogLevel::Info, LogLevel::Debug1, LogLevel::Debug2);
    OperationalLogGuard logs;
    logs.capture->set_level(level);
    RuntimeFixture f;
    f.create_runtime();
    REQUIRE(f.run([&] {
        f.runtime->request_stop();
        return EXIT_SUCCESS;
    }) == EXIT_SUCCESS);
    auto records = logs.capture->records();
    REQUIRE(records.size() == (level == LogLevel::Debug2 ? 3U : 2U));
    CHECK(records.back().event == "jobud.ready");
    auto const& inventory = records[records.size() - 2];
    CHECK(inventory.event == "jobud.inventory.loaded");
    CHECK(inventory.level == LogLevel::Info);
    CHECK(inventory.message == "Loaded 1 queue, 0 active job definitions and 0 scheduled runs.");
    REQUIRE(inventory.fields.size() == 8);
    for (auto const& [name, value] : inventory.fields) {
        CHECK(value.as_uint() == (name == "queues_active" ? 1U : 0U));
    }
    if (level != LogLevel::Debug2) {
        return;
    }

    CHECK(records.front().event == "jobud.recovery.completed");
    CHECK(records.front().level == LogLevel::Debug2);
    CHECK(records.front().message == "Startup recovery completed; no repairs were needed.");
    REQUIRE(records.front().fields.size() == 8);
    for (auto const& [name, value] : records.front().fields) {
        CHECK(value.as_uint() == 0);
    }
}

TEST_CASE("Daemon committed recovery repairs remain visible at INFO", "[jobud][logging][recovery]")
{
    auto const          level   = GENERATE(LogLevel::Info, LogLevel::Debug1, LogLevel::Debug2);
    auto const          counter = GENERATE(std::string_view{"interrupted_attempts"},
                                           std::string_view{"suspended_queues"},
                                           std::string_view{"repaired_timing_rows"});
    OperationalLogGuard logs;
    logs.capture->set_level(level);
    RuntimeFixture f;
    if (counter == "interrupted_attempts") {
        f.seed(1, JobType::Cli, RunState::Running);
    }
    else if (counter == "suspended_queues") {
        f.storage.insert_queue(recovery_queue(recovery_id(2), QueueState::Suspending));
    }
    else {
        // An abandoned observation needs repair even when no attempt was interrupted.
        auto waiting     = f.seed(1);
        auto transaction = jb::db::Transaction::begin(f.storage.database);
        REQUIRE(transaction);
        detail::WaitRepository timing{f.storage.database};
        REQUIRE(timing.open_interval(waiting.run.id, {.utc_now = f.time.utc_now(), .epoch = recovery_id(900)}));
        REQUIRE(transaction->commit());
    }

    f.create_runtime();
    REQUIRE(f.run([&] {
        f.runtime->request_stop();
        return EXIT_SUCCESS;
    }) == EXIT_SUCCESS);
    auto const records    = logs.capture->records();
    auto const dispatched = counter == "repaired_timing_rows" && level >= LogLevel::Debug1;
    REQUIRE(records.size() == (dispatched ? 4U : 3U));
    CHECK(records[0].event == "jobud.recovery.completed");
    CHECK(records[0].level == LogLevel::Info);
    CHECK(records[0].message == "Startup recovery repaired persisted state.");
    REQUIRE(records[0].fields.size() == 8);
    CHECK(records[0].fields.at(std::string{counter}).as_uint() == 1);
    CHECK(records[1].event == "jobud.inventory.loaded");
    if (dispatched) {
        CHECK(records[2].event == "jobud.attempt.started");
    }
    CHECK(records.back().event == "jobud.ready");
}

TEST_CASE("Daemon inventory reports future and suspended work independently of eligibility", "[jobud][inventory]")
{
    OperationalLogGuard logs;
    logs.capture->set_level(LogLevel::Info);
    RuntimeFixture fixture;
    for (std::uint32_t i = 0; i < 2; ++i) {
        auto job     = fixture.storage.make_job(recovery_id(10 + i), recovery_id(1));
        job.schedule = OnceSchedule{UtcTimePoint{24h}};
        fixture.storage.insert_job(job);
        auto run            = fixture.storage.make_run(recovery_id(100 + i), job);
        run.run.planned_at  = UtcTimePoint{24h};
        run.run.runnable_at = UtcTimePoint{24h};
        fixture.storage.insert_run(run);
    }
    bool mixed = false;
    SECTION("one queue and two future jobs")
    {}
    SECTION("suspended owners and retries")
    {
        mixed = true;
        fixture.storage.insert_queue(recovery_queue(recovery_id(2), QueueState::Suspended));
        auto job  = fixture.storage.make_job(recovery_id(12), recovery_id(2), JobType::Http);
        job.state = JobState::Suspended;
        fixture.storage.insert_job(job);
        fixture.storage.insert_run(fixture.storage.make_run(recovery_id(102), job));
        auto retry = fixture.storage.make_job(recovery_id(13), recovery_id(2), JobType::Http);
        fixture.storage.insert_job(retry);
        fixture.storage.insert_run(fixture.storage.make_run(recovery_id(103), retry, RunState::RetryWait, 1));
    }
    fixture.create_runtime();
    CHECK(fixture.run([&] {
        fixture.runtime->request_stop();
        return EXIT_SUCCESS;
    }) == EXIT_SUCCESS);
    CHECK(fixture.record.starts.empty());
    auto const records = logs.capture->records();
    REQUIRE(records.size() == 2);
    auto const& inventory = records.front();
    CHECK(inventory.event == "jobud.inventory.loaded");
    CHECK(inventory.level == LogLevel::Info);
    CHECK(inventory.fields.at("queues_active").as_uint() == 1);
    CHECK(inventory.fields.at("jobs_active").as_uint() == (mixed ? 3U : 2U));
    CHECK(inventory.fields.at("runs_scheduled").as_uint() == (mixed ? 3U : 2U));
    CHECK(inventory.fields.at("queues_suspended").as_uint() == (mixed ? 1U : 0U));
    CHECK(inventory.fields.at("jobs_suspended").as_uint() == (mixed ? 1U : 0U));
    CHECK(inventory.fields.at("runs_retry_wait").as_uint() == (mixed ? 1U : 0U));
    CHECK(inventory.message == (mixed ? "Loaded 2 queues, 3 active job definitions and 3 scheduled runs; "
                                        "1 suspended queue; 1 suspended job definition; 1 run waiting to retry."
                                      : "Loaded 1 queue, 2 active job definitions and 2 scheduled runs."));
    CHECK(records.back().event == "jobud.ready");
}

TEST_CASE("Daemon idle sweeps keep notifications and cadence at every log threshold", "[jobud][logging][retention]")
{
    auto const          level = GENERATE(LogLevel::Info, LogLevel::Debug1, LogLevel::Debug2);
    OperationalLogGuard logs;
    logs.capture->set_level(level);
    RuntimeFixture f;
    f.options.history_sweep_interval        = 37s;
    f.options.telemetry_checkpoint_interval = 86400s;
    f.create_runtime();
    REQUIRE(f.run([&] {
        auto* retention = RuntimeTestAccess::retention(*f.runtime);
        REQUIRE(retention != nullptr);
        std::size_t batches = 0;
        std::size_t sweeps  = 0;
        retention->batch_completed.connect(f.runtime.get(), [&](RetentionPurgeCounts const& counts) {
            ++batches;
            CHECK(counts.runs == 0);
            CHECK(counts.idempotency_records == 0);
            CHECK(counts.jobs == 0);
            CHECK(counts.queues == 0);
        });
        retention->sweep_completed.connect(f.runtime.get(), [&](RetentionPurgeCounts const& counts) {
            ++sweeps;
            CHECK(counts.runs == 0);
            CHECK(counts.idempotency_records == 0);
            CHECK(counts.jobs == 0);
            CHECK(counts.queues == 0);
        });

        // Timer delivery, rather than log visibility, proves that every idle sweep ran.
        for (std::size_t expected = 1; expected <= 3; ++expected) {
            auto const previous_batches = batches;
            auto const before           = Clock::now();
            for (int step = 0; sweeps < expected && step < 20; ++step) {
                jb::core::priv::EventLoopTestAccess::fire_next_timer(*f.loop.loop);
            }
            auto const after = Clock::now();
            REQUIRE(sweeps == expected);
            CHECK(batches > previous_batches);
            auto const deadline = jb::core::priv::EventLoopTestAccess::next_timer_deadline(*f.loop.loop);
            REQUIRE(deadline);
            CHECK(*deadline >= before + 37s);
            CHECK(*deadline <= after + 37s);
        }
        f.runtime->request_stop();
        return EXIT_SUCCESS;
    }) == EXIT_SUCCESS);

    auto const records  = logs.capture->records();
    auto const expected = level == LogLevel::Debug2 ? 3 : 0;
    CHECK(std::ranges::count_if(records, [](auto const& message) {
              return message.event == "jobud.retention.completed";
          }) == expected);
    for (auto const& record : records) {
        if (record.event != "jobud.retention.completed") {
            continue;
        }
        CHECK(record.level == LogLevel::Debug2);
        CHECK(record.message == "Retention sweep completed; no records were removed.");
        REQUIRE(record.fields.size() == 4);
        for (auto const& [name, value] : record.fields) {
            CHECK(value.as_uint() == 0);
        }
    }
    CHECK(jb::core::priv::EventLoopTestAccess::active_timer_count(*f.loop.loop) == 0);
}

TEST_CASE("Daemon failure events retain only the first subsystem and stable code", "[jobud][logging]")
{
    OperationalLogGuard logs;
    RuntimeFixture      f;
    f.create_runtime();
    REQUIRE(f.runtime->run(
                []() -> RunnersResult {
                    return RunnersResult::failure({.category = ErrorCategory::Unavailable,
                                                   .code     = "net.http.backend_failed",
                                                   .message  = "stage916-private-command",
                                                   .detail   = "stage916-private-url-credentials"});
                },
                [] {
                    FAIL("failed startup cannot serve");
                    return EXIT_SUCCESS;
                }) == EXIT_FAILURE);
    f.runtime->fail("late", failure());
    auto records = logs.capture->records();
    REQUIRE(records.size() == 3);
    CHECK(records.front().event == "jobud.recovery.completed");
    CHECK(records.front().level == LogLevel::Debug2);
    CHECK(records[1].event == "jobud.inventory.loaded");
    CHECK(records.back().event == "jobud.failed");
    CHECK(records.back().level == LogLevel::Error);
    REQUIRE(records.back().fields.size() == 2);
    CHECK(records.back().fields.at("subsystem").as_string() == "runners");
    CHECK(records.back().fields.at("code").as_string() == "net.http.backend_failed");
    for (auto const& message : records) {
        auto encoded = serialize_json({.data = message.fields});
        REQUIRE(encoded);
        CHECK(encoded->find("stage916-private-") == std::string::npos);
        CHECK(message.message.find("stage916-private-") == std::string::npos);
    }
}

TEST_CASE("Daemon runtime failure preserves path context and the first failure boundary", "[jobud][logging][paths]")
{
    OperationalLogGuard logs;
    RuntimeFixture      f;
    f.create_runtime();
    jb::jobud::detail::PathFailure path_failure{
        .error      = {.code    = "jobud.path.unsafe",
                       .message = "private-path-backend",
                       .detail  = "artifact_owner_type_or_mode"},
        .diagnostic = jb::jobud::detail::PathDiagnostic{.role = jb::jobud::detail::PathRole::DatabaseArtifact,
                       .configured_path = "/state/database.sqlite",
                       .failing_path    = "/state/database.sqlite-wal",
                       .actual_mode     = 0644,
                       .actual_uid      = 1001,
                       .required_uid    = 1001,
                       .actual_gid      = 1002,
                       .actual_type     = std::filesystem::file_type::regular}
    };
    f.runtime->fail("database_paths", path_failure);
    f.runtime->fail("late", failure());
    CHECK(f.runtime->exit_code() == EXIT_FAILURE);
    CHECK(f.runtime->state() == RuntimeState::Stopping);
    auto const records = logs.capture->records();
    REQUIRE(records.size() == 1);
    CHECK(records.front().event == "jobud.failed");
    CHECK(records.front().message.find("/state/database.sqlite-wal") != std::string::npos);
    CHECK(records.front().message.find("private-path-backend") == std::string::npos);
    CHECK(records.front().fields.at("subsystem").as_string() == "database_paths");
    CHECK(records.front().fields.at("actual_mode").as_string() == "0644");
}

TEST_CASE("Daemon logs committed delays and completed sweeps through service subscriptions", "[jobud][logging]")
{
    OperationalLogGuard logs;
    RuntimeFixture      f;
    f.seed(1);
    auto waiting = f.seed(2);
    f.create_runtime();
    REQUIRE(f.run([&] {
        RuntimeTestAccess::scheduler(*f.runtime)->request_rescan();
        jb::core::priv::EventLoopTestAccess::fire_next_timer(*f.loop.loop);
        f.time.advance(11s);
        RuntimeTestAccess::scheduler(*f.runtime)->request_rescan();
        jb::core::priv::EventLoopTestAccess::fire_next_timer(*f.loop.loop);
        for (int step = 0; step < 20; ++step) {
            auto records = logs.capture->records();
            if (std::ranges::any_of(records,
                                    [](auto const& message) { return message.event == "jobud.retention.completed"; })) {
                break;
            }
            jb::core::priv::EventLoopTestAccess::fire_next_timer(*f.loop.loop);
        }
        f.runtime->request_stop();
        return EXIT_SUCCESS;
    }) == EXIT_SUCCESS);
    auto records = logs.capture->records();
    auto delayed =
        std::ranges::find_if(records, [](auto const& message) { return message.event == "jobud.run.delayed"; });
    REQUIRE(delayed != records.end());
    CHECK(delayed->level == LogLevel::Warning);
    CHECK(delayed->fields.at("run_id").as_string() == waiting.run.id.to_string());
    CHECK(delayed->fields.at("job_id").as_string() == waiting.run.job_id.to_string());
    CHECK(delayed->fields.at("queue_id").as_string() == waiting.run.queue_id.to_string());
    CHECK(delayed->fields.at("runnable_wait_us").as_int() == 11'000'000);
    CHECK(delayed->fields.at("threshold_ms").as_int() == 10'000);
    CHECK(delayed->fields.at("measurement").as_string() == "monotonic_observed");
    CHECK(std::ranges::count_if(records, [](auto const& message) { return message.event == "jobud.run.delayed"; }) ==
          1);
    auto swept =
        std::ranges::find_if(records, [](auto const& message) { return message.event == "jobud.retention.completed"; });
    REQUIRE(swept != records.end());
    CHECK(swept->level == LogLevel::Debug2);
    CHECK(swept->message == "Retention sweep completed; no records were removed.");
    REQUIRE(swept->fields.size() == 4);
    for (auto const& [name, value] : swept->fields) {
        CHECK(value.as_uint() == 0);
    }
}

TEST_CASE("Database cleanup diagnostics omit backend messages and details", "[jobud][logging][fault]")
{
    OperationalLogGuard logs;
    RuntimeFixture      f;
    auto                error = fault_error();
    error.message             = "stage916-private-sql-values";
    error.detail              = "stage916-private-backend-detail";
    SECTION("guard rollback")
    {
        auto transaction = jb::db::Transaction::begin(f.storage.database);
        REQUIRE(transaction);
        f.faults->faults.push_back({
            .at    = {.boundary = "connection", .operation = DatabaseOperation::Rollback},
            .error = error
        });
    }
    SECTION("database close")
    {
        REQUIRE(f.storage.database.close());
        auto database = std::make_unique<jb::db::Database>(std::make_unique<FaultDatabaseDriver>(
            std::make_unique<jb::db::sqlite::Driver>(jb::db::sqlite::Options{.database_file = f.storage.database_file}),
            f.faults));
        REQUIRE(database->open());
        f.faults->faults.push_back({
            .at    = {.boundary = "connection", .operation = DatabaseOperation::Close},
            .error = error
        });
        database.reset();
        REQUIRE(f.storage.database.open());
    }
    SECTION("direct rollback")
    {
        REQUIRE(f.storage.database.close());
        auto database = std::make_unique<jb::db::Database>(std::make_unique<FaultDatabaseDriver>(
            std::make_unique<jb::db::sqlite::Driver>(jb::db::sqlite::Options{.database_file = f.storage.database_file}),
            f.faults));
        REQUIRE(database->open());
        REQUIRE(database->transaction());
        f.faults->faults.push_back({
            .at    = {.boundary = "connection", .operation = DatabaseOperation::Rollback},
            .error = error
        });
        database.reset();
        REQUIRE(f.storage.database.open());
    }
    require_consumed_faults(*f.faults);
    auto records = logs.capture->records();
    REQUIRE(records.size() == 1);
    CHECK(records.front().message.find("db.io") != std::string::npos);
    CHECK(records.front().message.find("stage916-private-") == std::string::npos);
}
