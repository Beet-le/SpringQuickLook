#include "viewers/GitViewer.h"

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QTextBrowser>

namespace {

constexpr int kMaxStatusEntries = 200;
constexpr int kMaxCommits = 25;
constexpr int kMaxTags = 50;

QString findGit()
{
    const QString found = QStandardPaths::findExecutable(QStringLiteral("git"));
    if (!found.isEmpty())
        return found;
    // Common install locations when PATH does not carry git.
    QStringList candidates = {
        QStringLiteral("C:/Program Files/Git/cmd/git.exe"),
        QStringLiteral("C:/Program Files (x86)/Git/cmd/git.exe"),
        QDir::homePath() + QStringLiteral("/scoop/apps/git/current/cmd/git.exe"),
    };
#ifndef Q_OS_WIN
    candidates = {QStringLiteral("/usr/bin/git"), QStringLiteral("/usr/local/bin/git"),
                  QStringLiteral("/bin/git")};
#endif
    for (const QString& c : candidates)
        if (QFileInfo::exists(c))
            return c;
    return {};
}

QString section(const QString& title)
{
    return QStringLiteral("<h3 style='margin:14px 0 6px 0;'>%1</h3>").arg(title.toHtmlEscaped());
}

} // namespace

bool GitViewer::canHandle(const QString& path)
{
    const QFileInfo info(path);
    if (info.fileName() == QLatin1String(".git"))
        return true; // directory (normal/bare) or worktree link file
    return info.isDir() && QFileInfo::exists(path + QStringLiteral("/.git"));
}

void GitViewer::prepare(const QString& path, ViewerContext& ctx)
{
    const QFileInfo info(path);
    const QString name = info.fileName() == QLatin1String(".git")
        ? info.dir().dirName()
        : info.fileName();
    ctx.title = QStringLiteral("%1 \u2014 Git").arg(name);
    ctx.preferredSize = QSize(860, 620);
}

QString GitViewer::runGit(const QStringList& args) const
{
    if (m_gitExe.isEmpty())
        return {};
    QStringList full;
    if (!m_gitDir.isEmpty())
        full << QStringLiteral("--git-dir") << m_gitDir;
    else
        full << QStringLiteral("-C") << m_workDir;
    full << args;

    QProcess proc;
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start(m_gitExe, full);
    if (!proc.waitForStarted(5000) || !proc.waitForFinished(15000)) {
        proc.kill();
        return {};
    }
    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0)
        return {};
    return QString::fromUtf8(proc.readAllStandardOutput()).trimmed();
}

void GitViewer::load(const QString& path)
{
    m_gitExe = findGit();
    if (m_gitExe.isEmpty())
        return;

    const QFileInfo info(path);
    if (info.fileName() == QLatin1String(".git")) {
        const QString parent = info.absolutePath();
        if (info.isFile() || QFileInfo::exists(parent + QStringLiteral("/.git"))) {
            m_workDir = parent; // worktree link file or a normal ".git" folder
        } else {
            m_gitDir = path; // bare repository selected directly
            m_workDir = path;
        }
    } else {
        m_workDir = path;
    }

    m_branch = runGit({QStringLiteral("rev-parse"), QStringLiteral("--abbrev-ref"),
                       QStringLiteral("HEAD")});
    m_remotes = runGit({QStringLiteral("remote"), QStringLiteral("-v")})
                    .split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    m_remotes.removeDuplicates();

    const QString status = runGit({QStringLiteral("status"), QStringLiteral("--porcelain")});
    m_status = status.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    if (m_status.size() > kMaxStatusEntries) {
        m_status = m_status.mid(0, kMaxStatusEntries);
        m_truncated = true;
    }

    // Unit separator keeps subjects containing '|' or tabs intact.
    const QString log = runGit({QStringLiteral("log"),
                                QStringLiteral("-n") + QString::number(kMaxCommits),
                                QStringLiteral("--date=short"),
                                QStringLiteral("--pretty=format:%h%x1f%ad%x1f%an%x1f%s")});
    m_commits = log.split(QLatin1Char('\n'), Qt::SkipEmptyParts);

    m_branches = runGit({QStringLiteral("branch"), QStringLiteral("--format=%(refname:short)")})
                     .split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    m_tags = runGit({QStringLiteral("tag"), QStringLiteral("--list")})
                 .split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    if (m_tags.size() > kMaxTags) {
        m_tags = m_tags.mid(0, kMaxTags);
        m_truncated = true;
    }
}

QWidget* GitViewer::createWidget(const QString& path, ViewerContext& ctx)
{
    Q_UNUSED(path);
    Q_UNUSED(ctx);

    auto* browser = new QTextBrowser;
    browser->setOpenExternalLinks(false);
    browser->setFrameShape(QFrame::NoFrame);

    if (m_gitExe.isEmpty()) {
        browser->setHtml(QStringLiteral(
            "<p style='margin:24px;'>\u672a\u627e\u5230 git\uff0c\u65e0\u6cd5\u8bfb\u53d6\u4ed3\u5e93\u4fe1\u606f\u3002"
            "<br/>\u8bf7\u5b89\u88c5 Git \u5e76\u786e\u4fdd\u5176\u5728 PATH \u4e2d\u3002</p>"));
        return browser;
    }

    QString html = QStringLiteral(
        "<div style='font-family:\"Segoe UI\";'>"
        "<h2 style='margin:0 0 4px 0;'>%1</h2>"
        "<p style='color:#888;margin:0;'>%2</p>")
        .arg(m_workDir.toHtmlEscaped(),
             m_branch.isEmpty() ? QStringLiteral("(detached)") : m_branch.toHtmlEscaped());

    if (!m_remotes.isEmpty()) {
        html += section(QStringLiteral("Remotes"));
        html += QStringLiteral("<pre style='margin:0;'>%1</pre>")
                    .arg(m_remotes.join(QLatin1Char('\n')).toHtmlEscaped());
    }

    html += section(QStringLiteral("Status (%1)").arg(m_status.size()));
    if (m_status.isEmpty()) {
        html += QStringLiteral("<p style='color:#888;margin:0;'>working tree clean</p>");
    } else {
        html += QStringLiteral("<pre style='margin:0;'>%1</pre>")
                    .arg(m_status.join(QLatin1Char('\n')).toHtmlEscaped());
    }

    if (!m_branches.isEmpty()) {
        html += section(QStringLiteral("Branches"));
        html += QStringLiteral("<p style='margin:0;'>%1</p>")
                    .arg(m_branches.join(QStringLiteral(" \u00b7 ")).toHtmlEscaped());
    }
    if (!m_tags.isEmpty()) {
        html += section(QStringLiteral("Tags"));
        html += QStringLiteral("<p style='margin:0;'>%1</p>")
                    .arg(m_tags.join(QStringLiteral(" \u00b7 ")).toHtmlEscaped());
    }

    html += section(QStringLiteral("Recent commits"));
    if (m_commits.isEmpty()) {
        html += QStringLiteral("<p style='color:#888;margin:0;'>no commits</p>");
    } else {
        html += QStringLiteral("<table cellspacing='0' cellpadding='3' style='margin:0;'>");
        for (const QString& line : m_commits) {
            const QStringList parts = line.split(QChar(0x1f));
            if (parts.size() < 4)
                continue;
            html += QStringLiteral(
                "<tr><td style='font-family:Consolas;color:#4a9;'>%1</td>"
                "<td style='color:#888;'>%2</td><td>%3</td><td>%4</td></tr>")
                .arg(parts[0].toHtmlEscaped(), parts[1].toHtmlEscaped(),
                     parts[2].toHtmlEscaped(), parts[3].toHtmlEscaped());
        }
        html += QStringLiteral("</table>");
    }
    if (m_truncated)
        html += QStringLiteral("<p style='color:#888;'>\u2026 \u5185\u5bb9\u8fc7\u591a\uff0c\u5df2\u622a\u65ad</p>");
    html += QStringLiteral("</div>");

    browser->setHtml(html);
    return browser;
}