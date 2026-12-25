#include "xt/toast.h"

#include "xt/novus/notify.h"

namespace xt::toast
{
    using novus::Notify;
    using novus::ToastKind;

    void Info(std::string text)
    {
        Notify::Post(ToastKind::Info, {}, std::move(text));
    }

    void Success(std::string text)
    {
        Notify::Post(ToastKind::Success, {}, std::move(text));
    }

    void Warn(std::string text)
    {
        Notify::Post(ToastKind::Warning, {}, std::move(text));
    }

    void Error(std::string text)
    {
        Notify::Post(ToastKind::Error, {}, std::move(text));
    }

    void Info(std::string title, std::string text)
    {
        Notify::Post(ToastKind::Info, std::move(title), std::move(text));
    }

    void Success(std::string title, std::string text)
    {
        Notify::Post(ToastKind::Success, std::move(title), std::move(text));
    }

    void Warn(std::string title, std::string text)
    {
        Notify::Post(ToastKind::Warning, std::move(title), std::move(text));
    }

    void Error(std::string title, std::string text)
    {
        Notify::Post(ToastKind::Error, std::move(title), std::move(text));
    }
}
