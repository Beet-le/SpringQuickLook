#pragma once

#include <QRect>
#include <QString>

// Implemented by custom-painted viewer widgets (e.g. PDF pages) so the
// preview window's Ctrl+F find bar can search their content. Plain Qt text
// and item widgets are handled directly by PreviewWindow instead.
class SearchableWidget
{
public:
    virtual ~SearchableWidget() = default;

    // Counts case-insensitive matches of query and remembers them for
    // showMatch()/matchRect(). Returns the number of matches.
    virtual int countMatches(const QString& query) = 0;
    // Highlights match number index (0-based) inside the widget.
    virtual void showMatch(int index) = 0;
    // Rect of match number index in widget-local coordinates (for scrolling).
    virtual QRect matchRect(int index) const = 0;
    // Drops the remembered matches and any search highlight.
    virtual void clearMatches() = 0;
};
