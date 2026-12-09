#pragma once

#include <QString>

class IViewer;

namespace ViewerRegistry {

// Returns a new viewer instance for the path (caller owns it).
// Falls back to InfoPanelViewer, so the result is never null.
IViewer* findMatch(const QString& path);

} // namespace ViewerRegistry