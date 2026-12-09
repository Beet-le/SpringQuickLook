#include "viewers/TextViewer.h"

#include "viewers/CodeHighlighter.h"
#include "viewers/TextUtil.h"

#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QPainter>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QSet>
#include <QStringDecoder>
#include <QSyntaxHighlighter>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QVector>

#include <stdexcept>

namespace {

constexpr qint64 kMaxReadBytes = 20 * 1024 * 1024; // 20 MB safety cap

const QSet<QString>& textExtensions()
{
    static const QSet<QString> exts = {
        QStringLiteral("txt"), QStringLiteral("text"), QStringLiteral("log"),
        QStringLiteral("md"), QStringLiteral("markdown"), QStringLiteral("json"),
        QStringLiteral("xml"), QStringLiteral("xaml"), QStringLiteral("axaml"),
        QStringLiteral("cs"), QStringLiteral("cpp"), QStringLiteral("c"),
        QStringLiteral("h"), QStringLiteral("hpp"), QStringLiteral("py"),
        QStringLiteral("js"), QStringLiteral("ts"), QStringLiteral("jsx"),
        QStringLiteral("tsx"), QStringLiteral("java"), QStringLiteral("go"),
        QStringLiteral("rs"), QStringLiteral("rb"), QStringLiteral("php"),
        QStringLiteral("swift"), QStringLiteral("kt"), QStringLiteral("sql"),
        QStringLiteral("ini"), QStringLiteral("cfg"), QStringLiteral("conf"),
        QStringLiteral("yaml"), QStringLiteral("yml"), QStringLiteral("toml"),
        QStringLiteral("bat"), QStringLiteral("cmd"), QStringLiteral("ps1"),
        QStringLiteral("psm1"), QStringLiteral("sh"), QStringLiteral("bash"),
        QStringLiteral("css"), QStringLiteral("scss"), QStringLiteral("less"),
        QStringLiteral("html"), QStringLiteral("htm"), QStringLiteral("vue"),
        QStringLiteral("svelte"), QStringLiteral("lua"), QStringLiteral("pl"),
        QStringLiteral("r"), QStringLiteral("dart"), QStringLiteral("gradle"),
        QStringLiteral("properties"), QStringLiteral("gitignore"),
        QStringLiteral("gitattributes"), QStringLiteral("editorconfig"),
        QStringLiteral("resx"), QStringLiteral("csproj"), QStringLiteral("vcxproj"),
        QStringLiteral("props"), QStringLiteral("targets"), QStringLiteral("sln"),
        QStringLiteral("slnx"), QStringLiteral("manifest"), QStringLiteral("config"),
        QStringLiteral("nuspec"), QStringLiteral("cmake"), QStringLiteral("mk"),
        QStringLiteral("tex"), QStringLiteral("rst"), QStringLiteral("srt"),
        QStringLiteral("ass"), QStringLiteral("vtt"), QStringLiteral("lrc"),
    };
    return exts;
}

QString decodeText(const QByteArray& bytes)
{
    return TextUtil::decode(bytes);
}

class CodeEditor;

// Line-number gutter (canonical Qt CodeEditor pattern).
class LineNumberArea : public QWidget
{
public:
    explicit LineNumberArea(CodeEditor* editor);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    CodeEditor* m_editor;
};

class CodeEditor : public QPlainTextEdit
{
public:
    explicit CodeEditor(QWidget* parent = nullptr)
        : QPlainTextEdit(parent)
    {
        m_gutter = new LineNumberArea(this);
        connect(this, &QPlainTextEdit::blockCountChanged, this, [this](int) { updateGutterWidth(); });
        connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect& rect, int dy) {
            if (dy)
                m_gutter->scroll(0, dy);
            else
                m_gutter->update(0, rect.y(), m_gutter->width(), rect.height());
        });
        updateGutterWidth();
    }

    int gutterWidth() const
    {
        return 12 + fontMetrics().horizontalAdvance(QLatin1Char('9'))
            * qMax(3, QString::number(qMax(1, blockCount())).size());
    }

    void gutterPaint(QPaintEvent* e)
    {
        QPainter p(m_gutter);
        p.fillRect(e->rect(), QColor(0xf0, 0xf0, 0xf0));
        p.setPen(QColor(0x99, 0x99, 0x99));

        QTextBlock block = firstVisibleBlock();
        int blockNumber = block.blockNumber();
        int top = int(blockBoundingGeometry(block).translated(contentOffset()).top());
        int bottom = top + int(blockBoundingRect(block).height());

        while (block.isValid() && top <= e->rect().bottom()) {
            if (block.isVisible() && bottom >= e->rect().top())
                p.drawText(0, top, m_gutter->width() - 6, fontMetrics().height(),
                           Qt::AlignRight, QString::number(blockNumber + 1));
            block = block.next();
            top = bottom;
            bottom = top + int(blockBoundingRect(block).height());
            ++blockNumber;
        }
    }

protected:
    void resizeEvent(QResizeEvent* e) override
    {
        QPlainTextEdit::resizeEvent(e);
        const QRect cr = contentsRect();
        m_gutter->setGeometry(cr.left(), cr.top(), gutterWidth(), cr.height());
    }

private:
    void updateGutterWidth()
    {
        setViewportMargins(gutterWidth(), 0, 0, 0);
    }

    QWidget* m_gutter = nullptr;
};

LineNumberArea::LineNumberArea(CodeEditor* editor)
    : QWidget(editor), m_editor(editor)
{
}

QSize LineNumberArea::sizeHint() const
{
    return QSize(m_editor->gutterWidth(), 0);
}

void LineNumberArea::paintEvent(QPaintEvent* e)
{
    m_editor->gutterPaint(e);
}

} // namespace

bool TextViewer::canHandle(const QString& path)
{
    const QFileInfo info(path);
    if (!info.isFile())
        return false;
    return textExtensions().contains(info.suffix().toLower());
}

void TextViewer::prepare(const QString& path, ViewerContext& ctx)
{
    Q_UNUSED(path);
    ctx.preferredSize = QSize(900, 650);
}

void TextViewer::load(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        throw std::runtime_error("cannot open file");
    m_text = decodeText(f.read(kMaxReadBytes));
}

QWidget* TextViewer::createWidget(const QString& path, ViewerContext& ctx)
{
    Q_UNUSED(ctx);

    auto* editor = new CodeEditor;
    editor->setReadOnly(true);
    editor->setLineWrapMode(QPlainTextEdit::NoWrap);
    editor->setStyleSheet(QStringLiteral(
        "QPlainTextEdit { background: #ffffff; color: #1e1e1e; border: none; }"));

    QFont font;
    font.setFamilies({QStringLiteral("Cascadia Mono"), QStringLiteral("Consolas"),
                      QStringLiteral("Courier New")});
    font.setPointSize(10);
    editor->setFont(font);
    editor->setTabStopDistance(4 * editor->fontMetrics().horizontalAdvance(QLatin1Char(' ')));
    editor->setPlainText(m_text);
    new CodeHighlighter(editor->document(), QFileInfo(path).suffix().toLower());
    return editor;
}