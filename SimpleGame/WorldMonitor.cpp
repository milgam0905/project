#include "stdafx.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <winhttp.h>
#include "WorldMonitor.h"
#include "Profiler.h"
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <locale>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>

namespace
{
    using Clock = std::chrono::steady_clock;

    // Runs once on the telemetry worker, never on the render/update thread.
    bool LaunchDashboard()
    {
        std::wstring executable(32768, L'\0');
        const DWORD length =
            GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
        if (!length || length >= executable.size())
        {
            return false;
        }
        executable.resize(length);
        const auto directory = std::filesystem::path(executable).parent_path() / L"monitor";
        const auto script = directory / L"server.py";
        if (!std::filesystem::is_regular_file(script))
        {
            std::cerr
                << "[Monitor] Auto-open unavailable: monitor/server.py missing beside the executable. Rebuild the project.\n";
            return false;
        }

        for (const wchar_t* name : {L"py.exe", L"python.exe"})
        {
            std::wstring program(32768, L'\0');
            const DWORD found = SearchPathW(nullptr,
                                            name,
                                            nullptr,
                                            static_cast<DWORD>(program.size()),
                                            program.data(),
                                            nullptr);
            if (!found || found >= program.size())
            {
                continue;
            }
            program.resize(found);
            std::wstring command = L"\"" + program + L"\"";
            if (std::wstring(name) == L"py.exe")
            {
                command += L" -3";
            }
            command += L" -I -u \"" + script.wstring() + L"\" --open-browser --background";

            STARTUPINFOW startup{};
            startup.cb = sizeof(startup);
            startup.dwFlags = STARTF_USESHOWWINDOW;
            startup.wShowWindow = SW_HIDE;
            PROCESS_INFORMATION process{};
            if (!CreateProcessW(program.c_str(),
                                command.data(),
                                nullptr,
                                nullptr,
                                FALSE,
                                CREATE_NO_WINDOW,
                                nullptr,
                                directory.c_str(),
                                &startup,
                                &process))
            {
                continue;
            }
            CloseHandle(process.hThread);
            // A missing Python runtime can make py.exe exit immediately; try python.exe then.
            const DWORD wait = WaitForSingleObject(process.hProcess, 500);
            DWORD exitCode = 1;
            const bool launched =
                wait == WAIT_TIMEOUT ||
                (wait == WAIT_OBJECT_0 && GetExitCodeProcess(process.hProcess, &exitCode) &&
                 exitCode == 0);
            CloseHandle(process.hProcess);
            if (launched)
            {
                std::cout << "[Monitor] Auto-open requested: http://127.0.0.1:8765\n";
                return true;
            }
        }
        std::cerr
            << "[Monitor] Auto-open failed. Install Python 3.10+ and check %LOCALAPPDATA%/SimpleGame/monitor-server.log.\n";
        return false;
    }

    std::string Utf8(const std::wstring& value)
    {
        if (value.empty())
        {
            return {};
        }
        int size = WideCharToMultiByte(
            CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
        if (size <= 0)
        {
            return {};
        }
        std::string result(size, '\0');
        WideCharToMultiByte(CP_UTF8,
                            0,
                            value.data(),
                            static_cast<int>(value.size()),
                            &result[0],
                            size,
                            nullptr,
                            nullptr);
        return result;
    }

    std::string Quote(const std::string& value)
    {
        std::string result = "\"";
        const char hex[] = "0123456789abcdef";
        for (unsigned char c : value)
        {
            if (c == '"' || c == '\\')
            {
                result += '\\';
                result += static_cast<char>(c);
            }
            else if (c < 32)
            {
                result += "\\u00";
                result += hex[c >> 4];
                result += hex[c & 15];
            }
            else
            {
                result += static_cast<char>(c);
            }
        }
        return result + '"';
    }

    void Number(std::ostream& out, double value, bool unknown = false)
    {
        if (!std::isfinite(value) || unknown)
        {
            out << "null";
        }
        else
        {
            out << value;
        }
    }

    void Metrics(std::ostream& out, const std::map<std::string, double>& values)
    {
        out << '{';
        bool first = true;
        for (const auto& pair : values)
        {
            out << (first ? "" : ",") << Quote(pair.first) << ':';
            Number(out, pair.second);
            first = false;
        }
        out << '}';
    }

    struct HttpHandle
    {
        HINTERNET value = nullptr;

        explicit HttpHandle(HINTERNET value) : value(value)
        {
        }

        ~HttpHandle()
        {
            if (value)
            {
                WinHttpCloseHandle(value);
            }
        }

        HttpHandle(const HttpHandle&) = delete;
        HttpHandle& operator=(const HttpHandle&) = delete;
    };

    bool Send(const std::string& body, DWORD& status, DWORD& error)
    {
        status = error = 0;
        auto failed = [&]
        {
            error = GetLastError();
            return false;
        };
        // Fixed loopback destination, no proxies, no redirects, no game-thread networking.
        HttpHandle session(WinHttpOpen(L"SimpleGameMonitor/1",
                                       WINHTTP_ACCESS_TYPE_NO_PROXY,
                                       WINHTTP_NO_PROXY_NAME,
                                       WINHTTP_NO_PROXY_BYPASS,
                                       0));
        if (!session.value)
        {
            return failed();
        }
        WinHttpSetTimeouts(session.value, 250, 250, 250, 250);
        HttpHandle connection(WinHttpConnect(session.value, L"127.0.0.1", 8765, 0));
        if (!connection.value)
        {
            return failed();
        }
        HttpHandle request(WinHttpOpenRequest(connection.value,
                                              L"POST",
                                              L"/api/snapshots",
                                              nullptr,
                                              WINHTTP_NO_REFERER,
                                              WINHTTP_DEFAULT_ACCEPT_TYPES,
                                              0));
        if (!request.value)
        {
            return failed();
        }
        DWORD redirects = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        if (!WinHttpSetOption(
                request.value, WINHTTP_OPTION_REDIRECT_POLICY, &redirects, sizeof(redirects)))
        {
            return failed();
        }
        const wchar_t headers[] = L"Content-Type: application/json; charset=utf-8\r\n";
        if (!WinHttpSendRequest(request.value,
                                headers,
                                static_cast<DWORD>(-1),
                                const_cast<char*>(body.data()),
                                static_cast<DWORD>(body.size()),
                                static_cast<DWORD>(body.size()),
                                0) ||
            !WinHttpReceiveResponse(request.value, nullptr))
        {
            return failed();
        }
        DWORD size = sizeof(status);
        if (!WinHttpQueryHeaders(request.value,
                                 WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                 WINHTTP_HEADER_NAME_BY_INDEX,
                                 &status,
                                 &size,
                                 WINHTTP_NO_HEADER_INDEX))
        {
            return failed();
        }
        return status == 202;
    }

    std::string Serialize(const WorldMonitor::Snapshot& snapshot,
                          const std::string& worldId,
                          const std::string& instanceId,
                          std::uint64_t sequence)
    {
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out << std::fixed << std::setprecision(3) << std::boolalpha;
        out << "{\"schema\":\"world-monitor.v1\",\"type\":\"snapshot\",\"game_id\":\"simplegame\","
            << "\"world_id\":" << Quote(worldId) << ",\"instance_id\":" << Quote(instanceId)
            << ",\"sequence\":" << sequence << ",\"epoch\":" << snapshot.epoch
            << ",\"paused\":" << snapshot.paused << ",\"world_time_minutes\":";
        Number(out, snapshot.worldMinutes, snapshot.worldMinutes < 0);
        out << ",\"bounds\":{\"min_x\":" << snapshot.minX << ",\"min_y\":" << snapshot.minY
            << ",\"max_x\":" << snapshot.maxX << ",\"max_y\":" << snapshot.maxY << "},\"metrics\":";
        Metrics(out, snapshot.metrics);
        out << ",\"settlements\":[";
        bool first = true;
        for (const auto& town : snapshot.settlements)
        {
            out << (first ? "" : ",") << "{\"id\":" << Quote(town.id)
                << ",\"name\":" << Quote(Utf8(town.name)) << ",\"metrics\":";
            Metrics(out, town.metrics);
            out << '}';
            first = false;
        }
        out << "],\"entities\":[";
        first = true;
        for (const auto& entity : snapshot.entities)
        {
            out << (first ? "" : ",") << "{\"id\":" << Quote(entity.id)
                << ",\"name\":" << Quote(Utf8(entity.name)) << ",\"kind\":" << Quote(entity.kind)
                << ",\"settlement_id\":"
                << (entity.settlementId.empty() ? "null" : Quote(entity.settlementId))
                << ",\"role\":" << Quote(entity.role) << ",\"action\":" << Quote(entity.action)
                << ",\"action_label\":" << Quote(Utf8(entity.actionLabel))
                << ",\"target_id\":" << (entity.targetId.empty() ? "null" : Quote(entity.targetId))
                << ",\"position\":{\"x\":" << entity.x << ",\"y\":" << entity.y << "},\"health\":";
            Number(out, entity.health, entity.health < 0);
            out << ",\"max_health\":";
            Number(out, entity.maxHealth, entity.maxHealth < 0);
            out << ",\"alive\":" << entity.alive << ",\"active\":" << entity.active
                << ",\"visible\":" << entity.visible << ",\"hostile\":" << entity.hostile
                << ",\"metrics\":";
            Metrics(out, entity.metrics);
            out << ",\"personality\":";
            Metrics(out, entity.personality);
            out << '}';
            first = false;
        }
        out << "]}";
        return out.str();
    }

    struct Client
    {
        std::string worldId, instanceId;
        std::unique_ptr<WorldMonitor::Snapshot> pending;
        std::uint64_t sequence = 0;
        std::mutex mutex;
        std::condition_variable changed;
        bool stopping = false;
        std::thread worker;
        Clock::time_point next = Clock::now();
        std::atomic<std::uint64_t> sent{0}, failed{0};
        std::uint64_t reportedSent = 0, reportedFailed = 0;
        std::atomic<int> lastStatus{0};
        std::atomic<DWORD> lastHttpStatus{0}, lastWinHttpError{0};
        std::atomic<double> lastSendMs{0}, lastSerializeMs{0};
        std::atomic<std::uint64_t> serializedBytes{0}, oversized{0};
        std::atomic<int> dashboardLaunchStatus{0};
        std::atomic<double> dashboardLaunchMs{0};

        explicit Client(const std::string& world, bool openDashboard) : worldId(world)
        {
            FILETIME time;
            GetSystemTimeAsFileTime(&time);
            ULARGE_INTEGER stamp;
            stamp.LowPart = time.dwLowDateTime;
            stamp.HighPart = time.dwHighDateTime;
            instanceId =
                std::to_string(GetCurrentProcessId()) + "-" + std::to_string(stamp.QuadPart);
            worker = std::thread(
                [this, openDashboard]
                {
                    if (openDashboard)
                    {
                        const auto started = Clock::now();
                        try
                        {
                            dashboardLaunchStatus = LaunchDashboard() ? 1 : -1;
                        }
                        catch (const std::exception& error)
                        {
                            dashboardLaunchStatus = -1;
                            std::cerr << "[Monitor] Auto-open failed: " << error.what() << '\n';
                        }
                        dashboardLaunchMs =
                            std::chrono::duration<double, std::milli>(Clock::now() - started)
                                .count();
                    }
                    DWORD loggedStatus = MAXDWORD, loggedError = MAXDWORD;
                    bool connectionReported = false;
                    for (;;)
                    {
                        std::unique_ptr<WorldMonitor::Snapshot> snapshot;
                        {
                            std::unique_lock<std::mutex> lock(mutex);
                            changed.wait(lock,
                                         [this]
                                         {
                                             return stopping || pending != nullptr;
                                         });
                            if (stopping)
                            {
                                return;
                            }
                            snapshot = std::move(pending);
                        }
                        const auto serializationStarted = Clock::now();
                        std::string body;
                        try
                        {
                            body = Serialize(*snapshot, worldId, instanceId, ++sequence);
                        }
                        catch (...)
                        {
                            ++failed;
                            lastStatus = -1;
                            continue;
                        }
                        snapshot.reset();
                        lastSerializeMs = std::chrono::duration<double, std::milli>(
                                              Clock::now() - serializationStarted)
                                              .count();
                        if (body.size() > 1024 * 1024)
                        {
                            ++oversized;
                            continue;
                        }
                        serializedBytes.fetch_add(body.size());
                        const auto started = Clock::now();
                        DWORD httpStatus = 0, winHttpError = 0;
                        const bool delivered = Send(body, httpStatus, winHttpError);
                        lastHttpStatus = httpStatus;
                        lastWinHttpError = winHttpError;
                        lastSendMs =
                            std::chrono::duration<double, std::milli>(Clock::now() - started)
                                .count();
                        if (delivered)
                        {
                            ++sent;
                            lastStatus = 1;
                            if (!connectionReported)
                            {
                                std::cout << "[Monitor] Game snapshots connected (HTTP 202).\n";
                                connectionReported = true;
                            }
                        }
                        else
                        {
                            ++failed;
                            lastStatus = -1;
                            if (connectionReported || httpStatus != loggedStatus ||
                                winHttpError != loggedError)
                            {
                                std::cerr << "[Monitor] Snapshot delivery failed: HTTP "
                                          << httpStatus << ", WinHTTP error " << winHttpError
                                          << ".\n";
                            }
                            connectionReported = false;
                            loggedStatus = httpStatus;
                            loggedError = winHttpError;
                            std::unique_lock<std::mutex> lock(mutex);
                            changed.wait_for(lock,
                                             std::chrono::seconds(2),
                                             [this]
                                             {
                                                 return stopping;
                                             });
                            if (stopping)
                            {
                                return;
                            }
                        }
                    }
                });
        }

        ~Client()
        {
            {
                std::lock_guard<std::mutex> lock(mutex);
                stopping = true;
                pending.reset();
            }
            changed.notify_one();
            if (worker.joinable())
            {
                worker.join();
            }
        }
    };

    std::unique_ptr<Client> client;
} // namespace

std::uint64_t WorldMonitor::NextEpoch()
{
    static std::uint64_t epoch = 0;
    return ++epoch;
}

void WorldMonitor::Start(const std::string& worldId, bool openDashboard)
{
    Stop();
    client.reset(new Client(worldId, openDashboard));
}

bool WorldMonitor::IsDue()
{
    if (!client || Clock::now() < client->next)
    {
        return false;
    }
    client->next = Clock::now() + std::chrono::seconds(1);
    return true;
}

bool WorldMonitor::Enabled()
{
    return client != nullptr;
}

void WorldMonitor::Publish(Snapshot snapshot)
{
    if (!client)
    {
        return;
    }
    Profiler::Scope scope("monitor.enqueue");
    Profiler::Gauge("monitor.entity_count", static_cast<double>(snapshot.entities.size()));
    auto pending = std::make_unique<Snapshot>(std::move(snapshot));
    {
        std::lock_guard<std::mutex> lock(client->mutex);
        if (client->pending)
        {
            Profiler::Count("monitor.coalesced_snapshots");
        }
        client->pending = std::move(pending);
    }
    client->changed.notify_one();
    const auto sent = client->sent.load(), failed = client->failed.load();
    Profiler::Count("monitor.sent", sent - client->reportedSent);
    Profiler::Count("monitor.send_failures", failed - client->reportedFailed);
    client->reportedSent = sent;
    client->reportedFailed = failed;
    Profiler::Count("monitor.snapshot_bytes", client->serializedBytes.exchange(0));
    Profiler::Count("monitor.oversize_snapshots", client->oversized.exchange(0));
    Profiler::Gauge("monitor.last_serialize_wall_ms", client->lastSerializeMs.load());
    Profiler::Gauge("monitor.last_send_status", client->lastStatus.load());
    Profiler::Gauge("monitor.last_http_status", client->lastHttpStatus.load());
    Profiler::Gauge("monitor.last_winhttp_error", client->lastWinHttpError.load());
    Profiler::Gauge("monitor.last_send_wall_ms", client->lastSendMs.load());
    Profiler::Gauge("monitor.dashboard_launch_status", client->dashboardLaunchStatus.load());
    Profiler::Gauge("monitor.dashboard_launch_wall_ms", client->dashboardLaunchMs.load());
}

void WorldMonitor::Stop()
{
    client.reset();
}
