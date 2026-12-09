#include "viewers/ViewerRegistry.h"

#include "viewers/CsvViewer.h"
#include "viewers/ArchiveViewer.h"
#include "viewers/FolderViewer.h"
#include "viewers/GitViewer.h"
#include "viewers/HtmlViewer.h"
#include "viewers/ImageViewer.h"
#include "viewers/InfoPanelViewer.h"
#include "viewers/MarkdownViewer.h"
#include "viewers/OfficeViewer.h"
#include "viewers/PdfViewer.h"
#include "viewers/TextViewer.h"
#include "viewers/VideoViewer.h"

namespace {

using Factory = IViewer* (*)();

// Ordered by priority, highest first (mirrors PluginManager's Priority sort).
const Factory kFactories[] = {
    []() -> IViewer* { return new PdfViewer; },
    []() -> IViewer* { return new ImageViewer; },
    []() -> IViewer* { return new VideoViewer; },
    []() -> IViewer* { return new ArchiveViewer; },
    []() -> IViewer* { return new CsvViewer; },
    []() -> IViewer* { return new OfficeViewer; },
    []() -> IViewer* { return new MarkdownViewer; },
    []() -> IViewer* { return new HtmlViewer; },
    []() -> IViewer* { return new TextViewer; },
    []() -> IViewer* { return new GitViewer; },
    []() -> IViewer* { return new FolderViewer; },
};

} // namespace

namespace ViewerRegistry {

IViewer* findMatch(const QString& path)
{
    for (const Factory factory : kFactories) {
        IViewer* viewer = factory();
        bool can = false;
        try {
            can = viewer->canHandle(path);
        } catch (...) {
            can = false;
        }
        if (can)
            return viewer;
        delete viewer;
    }
    return new InfoPanelViewer;
}

} // namespace ViewerRegistry