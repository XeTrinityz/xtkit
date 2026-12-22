#include "xt/toast.h"

#include "xt/novus/notify.h"

namespace xt::toast
{
    void Info(std::string text)
    {
        novus::Notify::Info(std::move(text));
    }

    void Success(std::string text)
    {
        novus::Notify::Success(std::move(text));
    }

    void Warn(std::string text)
    {
        novus::Notify::Warn(std::move(text));
    }

    void Error(std::string text)
    {
        novus::Notify::Error(std::move(text));
    }
}
