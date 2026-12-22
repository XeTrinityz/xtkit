#pragma once

#include <string>

// A short note in the corner of the screen, like a job that finished or failed. Any thread. It shows in both layouts,
// open or closed, and goes in the log too.
namespace xt::toast
{
    void Info(std::string text);
    void Success(std::string text);
    void Warn(std::string text);
    void Error(std::string text);
}
