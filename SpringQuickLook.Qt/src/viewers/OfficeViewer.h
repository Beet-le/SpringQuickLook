#pragma once

#include "viewers/IViewer.h"

#include <functional>
#include <memory>

class PdfViewer;

// Office preview: document -> PDF -> pdfium pipeline. Windows uses the bundled
// .NET OfficeBridge (Syncfusion); other platforms use LibreOffice headless.
// Mirrors the C# OfficeViewer format coverage.
class OfficeViewer : public IViewer
{
public:
    int priority() const override { return 90; }
    bool canHandle(const QString& path) override;
    void prepare(const QString& path, ViewerContext& ctx) override;
    void load(const QString& path) override;
    QWidget* createWidget(const QString& path, ViewerContext& ctx) override;
    void cleanup() override;

private:
    struct PdfCleanupState;

    std::unique_ptr<PdfViewer> m_pdf;
    std::shared_ptr<PdfCleanupState> m_pdfState;
    std::function<void(const QString&)> m_statusCallback;
    std::function<bool()> m_isCancelled;
    bool m_pdfLoaded = false;
};