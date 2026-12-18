#pragma once

#include <QSize>
#include <QString>
#include <QWidget>

#include <functional>

// Per-preview context, mirroring the C# ContextObject subset we need.
struct ViewerContext {
    QString path; // absolute path being previewed (used by caption actions)
    QString title;
    QSize preferredSize{800, 600};
    bool canResize = true;
    bool fullWindowDragging = false;
    std::function<void(const QString&)> onStatus;
    // True once the load has been superseded (newer selection or window
    // closed); long-running viewers should abort promptly.
    std::function<bool()> isCancelled;
};

// C++ mirror of the C# IViewer contract, split for thread safety:
//   canHandle/prepare  -> GUI thread, must be fast
//   load               -> worker thread, heavy IO/parsing, no GUI calls
//   createWidget       -> GUI thread, builds the UI from loaded data
//   cleanup            -> GUI thread, releases resources on close
// Viewers are created on demand and destroyed when the preview closes.
class IViewer
{
public:
    virtual ~IViewer() = default;

    virtual int priority() const = 0;
    virtual bool canHandle(const QString& path) = 0;

    virtual void prepare(const QString& path, ViewerContext& ctx)
    {
        Q_UNUSED(path);
        Q_UNUSED(ctx);
    }
    virtual void load(const QString& path) { Q_UNUSED(path); }
    virtual QWidget* createWidget(const QString& path, ViewerContext& ctx) = 0;
    virtual void cleanup() {}
};