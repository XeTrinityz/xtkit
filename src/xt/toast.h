#pragma once

#include <string>

// A short note beside the menu, or in the corner while it's closed, like a job that finished or failed. Any thread. It
// shows in both layouts and goes in the log too.
namespace xt::toast
{
    void Info(std::string text);
    void Success(std::string text);
    void Warn(std::string text);
    void Error(std::string text);

    // With what it's about over the text, like the name of the row that ran. Its next result takes this one's place, and
    // the same one again counts up.
    void Info(std::string title, std::string text);
    void Success(std::string title, std::string text);
    void Warn(std::string title, std::string text);
    void Error(std::string title, std::string text);
}
