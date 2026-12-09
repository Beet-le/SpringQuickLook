#pragma once

#include "viewers/IViewer.h"

#include <QStringList>

// Git repository preview driven by git.exe (same approach as the community
// GitViewer plugin): results always match the local git config, .gitignore
// semantics, worktrees and submodules. Triggers on a ".git" entry or on a
// directory that contains one.
class GitViewer : public IViewer
{
public:
    int priority() const override { return 60; }
    bool canHandle(const QString& path) override;
    void prepare(const QString& path, ViewerContext& ctx) override;
    void load(const QString& path) override;
    QWidget* createWidget(const QString& path, ViewerContext& ctx) override;

private:
    QString runGit(const QStringList& args) const;

    QString m_gitExe;
    QString m_workDir;   // working tree root (or the repo dir itself)
    QString m_gitDir;    // set instead of m_workDir for bare ".git" selections
    QString m_branch;
    QStringList m_remotes;
    QStringList m_status;
    QStringList m_commits;
    QStringList m_branches;
    QStringList m_tags;
    bool m_truncated = false;
};