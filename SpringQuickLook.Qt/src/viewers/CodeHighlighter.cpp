#include "viewers/CodeHighlighter.h"

#include <QColor>
#include <QFont>
#include <QStringList>
#include <QTextDocument>

CodeHighlighter::CodeHighlighter(QTextDocument* doc, const QString& suffix)
    : QSyntaxHighlighter(doc)
{
    QTextCharFormat kw;
    kw.setForeground(QColor(0x00, 0x00, 0xff));
    kw.setFontWeight(QFont::Bold);
    QTextCharFormat str;
    str.setForeground(QColor(0xa3, 0x15, 0x15));
    QTextCharFormat com;
    com.setForeground(QColor(0x00, 0x80, 0x00));
    com.setFontItalic(true);
    QTextCharFormat num;
    num.setForeground(QColor(0x09, 0x86, 0x58));
    QTextCharFormat pre;
    pre.setForeground(QColor(0x79, 0x5e, 0x26));

    const QStringList keywords = {
        QStringLiteral("if"), QStringLiteral("else"), QStringLiteral("for"),
        QStringLiteral("while"), QStringLiteral("return"), QStringLiteral("class"),
        QStringLiteral("struct"), QStringLiteral("enum"), QStringLiteral("public"),
        QStringLiteral("private"), QStringLiteral("protected"), QStringLiteral("static"),
        QStringLiteral("const"), QStringLiteral("void"), QStringLiteral("int"),
        QStringLiteral("float"), QStringLiteral("double"), QStringLiteral("bool"),
        QStringLiteral("char"), QStringLiteral("auto"), QStringLiteral("new"),
        QStringLiteral("delete"), QStringLiteral("template"), QStringLiteral("typename"),
        QStringLiteral("namespace"), QStringLiteral("using"), QStringLiteral("virtual"),
        QStringLiteral("override"), QStringLiteral("final"), QStringLiteral("nullptr"),
        QStringLiteral("true"), QStringLiteral("false"), QStringLiteral("this"),
        QStringLiteral("switch"), QStringLiteral("case"), QStringLiteral("break"),
        QStringLiteral("continue"), QStringLiteral("default"), QStringLiteral("do"),
        QStringLiteral("typedef"), QStringLiteral("unsigned"), QStringLiteral("signed"),
        QStringLiteral("long"), QStringLiteral("short"), QStringLiteral("try"),
        QStringLiteral("catch"), QStringLiteral("throw"), QStringLiteral("finally"),
        QStringLiteral("import"), QStringLiteral("export"), QStringLiteral("package"),
        QStringLiteral("func"), QStringLiteral("var"), QStringLiteral("let"),
        QStringLiteral("fn"), QStringLiteral("impl"), QStringLiteral("pub"),
        QStringLiteral("mod"), QStringLiteral("use"), QStringLiteral("match"),
        QStringLiteral("async"), QStringLiteral("await"), QStringLiteral("yield"),
        QStringLiteral("def"), QStringLiteral("pass"), QStringLiteral("raise"),
        QStringLiteral("with"), QStringLiteral("as"), QStringLiteral("from"),
        QStringLiteral("del"), QStringLiteral("global"), QStringLiteral("elif"),
        QStringLiteral("except"), QStringLiteral("lambda"), QStringLiteral("None"),
        QStringLiteral("True"), QStringLiteral("False"), QStringLiteral("self"),
        QStringLiteral("function"), QStringLiteral("interface"), QStringLiteral("extends"),
        QStringLiteral("implements"), QStringLiteral("readonly"), QStringLiteral("abstract"),
    };
    m_rules.append({QRegularExpression(QStringLiteral("\\b(%1)\\b").arg(keywords.join(QLatin1Char('|')))), kw});
    m_rules.append({QRegularExpression(QStringLiteral("\\b[0-9]+(\\.[0-9]+)?\\b")), num});
    m_rules.append({QRegularExpression(QStringLiteral(R"("[^"\\]*(\\.[^"\\]*)*")")), str});
    m_rules.append({QRegularExpression(QStringLiteral(R"('[^'\\]*(\\.[^'\\]*)*')")), str});
    m_rules.append({QRegularExpression(QStringLiteral("^\\s*#\\w+")), pre});
    m_rules.append({QRegularExpression(QStringLiteral("//[^\n]*")), com});

    const QStringList hashComment = {QStringLiteral("py"), QStringLiteral("sh"),
        QStringLiteral("bash"), QStringLiteral("rb"), QStringLiteral("yaml"),
        QStringLiteral("yml"), QStringLiteral("toml"), QStringLiteral("ps1"),
        QStringLiteral("r"), QStringLiteral("pl")};
    if (hashComment.contains(suffix))
        m_rules.append({QRegularExpression(QStringLiteral("#[^\n]*")), com});

    m_commentStart = QRegularExpression(QStringLiteral("/\\*"));
    m_commentEnd = QRegularExpression(QStringLiteral("\\*/"));
    m_multiComment = com;
}

void CodeHighlighter::highlightBlock(const QString& text)
{
    for (const Rule& rule : m_rules) {
        auto it = rule.pattern.globalMatch(text);
        while (it.hasNext()) {
            const auto m = it.next();
            setFormat(m.capturedStart(), m.capturedLength(), rule.format);
        }
    }

    setCurrentBlockState(0);
    int startIndex = 0;
    if (previousBlockState() != 1)
        startIndex = text.indexOf(m_commentStart);
    while (startIndex >= 0) {
        const auto endMatch = m_commentEnd.match(text, startIndex);
        int len;
        if (!endMatch.hasMatch()) {
            setCurrentBlockState(1);
            len = text.size() - startIndex;
        } else {
            len = endMatch.capturedStart() - startIndex + endMatch.capturedLength();
        }
        setFormat(startIndex, len, m_multiComment);
        startIndex = text.indexOf(m_commentStart, startIndex + len);
    }
}