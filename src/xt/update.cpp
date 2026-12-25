#include "xt/update.h"

#include <windows.h>

#include <winhttp.h>

#include <array>
#include <atomic>
#include <charconv>
#include <exception>
#include <format>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

#include <nlohmann/json.hpp>

#include "xt/core/log.h"
#include "xt/mod.h"
#include "xt/toast.h"

namespace xt::update
{
    namespace
    {
        using Numbers = std::array<int, 3>;

        constexpr int StepTimeout = 4000;
        constexpr size_t MaxReply = 1024 * 1024;

        std::string page;
        std::atomic<bool> asked = false;
        std::jthread worker;
        std::mutex lock;
        std::string found;

        struct Closer
        {
            void operator()(void* handle) const
            {
                WinHttpCloseHandle(handle);
            }
        };
        using Handle = std::unique_ptr<void, Closer>;

        // "v1.4" or "1.4.0". Nothing for any other kind of tag.
        std::optional<Numbers> Parse(std::string_view text)
        {
            if (text.starts_with('v') || text.starts_with('V'))
                text.remove_prefix(1);
            Numbers numbers{};
            const char* at = text.data();
            const char* const end = at + text.size();
            for (size_t i = 0; i < numbers.size(); ++i)
            {
                const auto [next, error] = std::from_chars(at, end, numbers[i]);
                if (error != std::errc() || numbers[i] < 0)
                    return std::nullopt;
                if (next == end)
                    return numbers;
                if (*next != '.')
                    return std::nullopt;
                at = next + 1;
            }
            return std::nullopt;
        }

        // Nothing when it failed, which is logged here. A player who is offline doesn't need to hear about it.
        std::optional<std::string> Ask()
        {
            const auto failed = [](std::string_view what) {
                log::Info("update: couldn't check, {} failed with {}", what, GetLastError());
                return std::nullopt;
            };
            const Handle session(WinHttpOpen(
                mod::WideId().c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
            if (!session || !WinHttpSetTimeouts(session.get(), StepTimeout, StepTimeout, StepTimeout, StepTimeout))
                return failed("the session");
            const Handle server(WinHttpConnect(session.get(), L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0));
            if (!server)
                return failed("the connection");
            const std::wstring path = L"/repos/XeTrinityz/" + mod::WideId() + L"/releases/latest";
            const Handle request(WinHttpOpenRequest(server.get(), L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
            if (!request ||
                !WinHttpSendRequest(request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
                !WinHttpReceiveResponse(request.get(), nullptr))
                return failed("the request");

            DWORD status = 0;
            DWORD size = sizeof(status);
            if (!WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                    WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX))
                return failed("the status");
            if (status != HTTP_STATUS_OK)
            {
                log::Info("update: no release to compare with, GitHub answered {}", status);
                return std::nullopt;
            }

            std::string reply;
            std::array<char, 8192> part;
            for (;;)
            {
                DWORD read = 0;
                if (!WinHttpReadData(request.get(), part.data(), static_cast<DWORD>(part.size()), &read))
                    return failed("the reply");
                if (!read)
                    return reply;
                reply.append(part.data(), read);
                if (reply.size() > MaxReply)
                {
                    log::Info("update: the reply was too long");
                    return std::nullopt;
                }
            }
        }
    }

    void SetPage(std::string_view url)
    {
        page = url;
    }

    const std::string& Page()
    {
        return page;
    }

    void Check()
    {
        if (page.empty() || asked.exchange(true))
            return;
        worker = std::jthread([] {
            try
            {
                if (const auto reply = Ask())
                    Read(*reply);
            }
            catch (const std::exception& error)
            {
                log::Warn("update: {}", error.what());
            }
        });
    }

    void Stop()
    {
        if (worker.joinable())
            worker.join();
    }

    void Read(std::string_view reply)
    {
        const auto release = nlohmann::json::parse(reply, nullptr, false);
        const auto tag = release.is_object() ? release.find("tag_name") : release.end();
        const auto latest = tag != release.end() && tag->is_string() ? Parse(tag->get_ref<const std::string&>()) : std::nullopt;
        const auto current = Parse(mod::Version());
        if (!latest || !current)
        {
            log::Warn("update: the latest release or this build has no version like 1.4.0");
            return;
        }
        if (*latest <= *current)
        {
            log::Info("update: this is the latest version");
            return;
        }
        const std::string version = std::format("{}.{}.{}", (*latest)[0], (*latest)[1], (*latest)[2]);
        {
            std::scoped_lock guard(lock);
            found = version;
        }
        toast::Info("Update Available", "Version " + version + " is out. Get it in Settings, About.");
    }

    std::string Found()
    {
        std::scoped_lock guard(lock);
        return found;
    }
}
