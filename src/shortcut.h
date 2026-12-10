#pragma once

#include <QObject>
#include <QTimer>

#include <functional>
#include <memory>

class Shortcut : public QObject {
public:
    Shortcut();
    ~Shortcut() override;
    bool grab();

    std::function<void()> pressed;
    std::function<void()> released;

private:
    struct Connection;
    std::unique_ptr<Connection> x_;
    QTimer releaseCheck_;
    bool active_ = false;
};
