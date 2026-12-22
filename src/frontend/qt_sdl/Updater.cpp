/*
    Copyright 2016-2025 melonDS team

    This file is part of melonDS.

    melonDS is free software: you can redistribute it and/or modify it under
    the terms of the GNU General Public License as published by the Free
    Software Foundation, either version 3 of the License, or (at your option)
    any later version.

    melonDS is distributed in the hope that it will be useful, but WITHOUT ANY
    WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
    FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.

    You should have received a copy of the GNU General Public License along
    with melonDS. If not, see http://www.gnu.org/licenses/.
*/

#include "Updater.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QPointer>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QRegularExpression>

#include <atomic>
#include <functional>
#include <memory>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#endif

namespace Updater
{

namespace
{

const wchar_t* kReleasesURL = L"https://api.github.com/repos/Parfaitement/melonDS-plus/releases?per_page=10";
const char* kAssetName = "melonDS+.exe";

struct Release
{
    QString tag, notes, url;
    qint64 size = 0;
};

// "v0.2.0-beta" -> {0,2,0}, prerelease = true
struct Version
{
    QList<int> nums;
    bool pre = false;

    explicit Version(QString s)
    {
        if (s.startsWith('v') || s.startsWith('V')) s.remove(0, 1);
        int dash = s.indexOf('-');
        pre = dash >= 0;
        for (const QString& n : s.left(dash).split('.')) nums << n.toInt();
        while (nums.size() < 3) nums << 0;
    }

    bool newerThan(const Version& o) const
    {
        for (int i = 0; i < std::min(nums.size(), o.nums.size()); i++)
            if (nums[i] != o.nums[i]) return nums[i] > o.nums[i];
        return o.pre && !pre;
    }
};

#ifdef _WIN32

// GET over HTTPS (redirects followed); sink returns false to abort
bool httpGet(const wchar_t* url, const std::function<bool(const char*, DWORD, qint64)>& sink)
{
    URL_COMPONENTS uc = {};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256], path[2048];
    uc.lpszHostName = host; uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path; uc.dwUrlPathLength = 2048;
    wchar_t extra[2048];
    uc.lpszExtraInfo = extra; uc.dwExtraInfoLength = 2048;
    if (!WinHttpCrackUrl(url, 0, 0, &uc)) return false;
    std::wstring fullPath = std::wstring(path, uc.dwUrlPathLength) + std::wstring(extra, uc.dwExtraInfoLength);

    bool ok = false;
    HINTERNET session = WinHttpOpen(L"melonDS-plus-updater", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET conn = session ? WinHttpConnect(session, host, uc.nPort, 0) : nullptr;
    HINTERNET req = conn ? WinHttpOpenRequest(conn, L"GET", fullPath.c_str(), nullptr, WINHTTP_NO_REFERER,
                                              WINHTTP_DEFAULT_ACCEPT_TYPES,
                                              uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : nullptr;
    if (req)
    {
        WinHttpSetTimeouts(req, 10000, 10000, 15000, 30000);
        const wchar_t* headers = L"Accept: application/vnd.github+json, application/octet-stream\r\n";
        if (WinHttpSendRequest(req, headers, (DWORD)-1, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(req, nullptr))
        {
            DWORD status = 0, len = sizeof(status);
            WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &status, &len, WINHTTP_NO_HEADER_INDEX);
            if (status == 200)
            {
                ok = true;
                qint64 done = 0;
                char buf[64 * 1024];
                for (;;)
                {
                    DWORD got = 0;
                    if (!WinHttpReadData(req, buf, sizeof(buf), &got)) { ok = false; break; }
                    if (got == 0) break;
                    done += got;
                    if (!sink(buf, got, done)) { ok = false; break; }
                }
            }
        }
    }
    if (req) WinHttpCloseHandle(req);
    if (conn) WinHttpCloseHandle(conn);
    if (session) WinHttpCloseHandle(session);
    return ok;
}

#endif

// newest published release that has our exe attached
bool fetchLatest(Release& out)
{
#ifdef _WIN32
    QByteArray json;
    if (!httpGet(kReleasesURL, [&](const char* d, DWORD n, qint64) { json.append(d, n); return json.size() < 8 * 1024 * 1024; }))
        return false;

    QJsonArray releases = QJsonDocument::fromJson(json).array();
    for (const QJsonValue& v : releases)
    {
        QJsonObject r = v.toObject();
        if (r["draft"].toBool()) continue;
        for (const QJsonValue& a : r["assets"].toArray())
        {
            QJsonObject asset = a.toObject();
            if (asset["name"].toString() != kAssetName) continue;
            out.tag = r["tag_name"].toString();
            out.notes = r["body"].toString();
            out.url = asset["browser_download_url"].toString();
            out.size = asset["size"].toInteger();
            return !out.url.isEmpty();
        }
    }
#endif
    return false;
}

QString exePath() { return QDir::toNativeSeparators(QCoreApplication::applicationFilePath()); }

// puts the downloaded exe in place of ours; the running exe can be renamed, not overwritten
bool swapExe(const QString& newExe, QString& error)
{
    QString cur = exePath();
    QString old = cur + ".old";
    QFile::remove(old);
    if (!QFile::rename(cur, old))
    {
        error = "Couldn't move the current melonDS+.exe out of the way.";
        return false;
    }
    if (!QFile::rename(newExe, cur))
    {
        QFile::rename(old, cur);
        error = "Couldn't put the new melonDS+.exe in place.";
        return false;
    }
    return true;
}

void restart()
{
    QProcess proc;
    proc.setProgram(exePath());
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("MELONDSPLUS_WAIT_PID", QString::number(QCoreApplication::applicationPid()));
    proc.setProcessEnvironment(env);
    proc.setWorkingDirectory(QFileInfo(exePath()).absolutePath());
    proc.startDetached();

    // a normal exit, so settings get saved; the new instance waits for it
    QApplication::closeAllWindows();
    QCoreApplication::quit();
}

void download(QWidget* parent, const Release& rel)
{
    auto* progress = new QProgressDialog("Downloading melonDS+ " + rel.tag + "...", "Cancel", 0, 1000, parent);
    progress->setWindowTitle("Update - melonDS+");
    progress->setMinimumDuration(0);
    progress->setAutoClose(false);
    progress->setAutoReset(false);
    progress->setValue(0);
    progress->show();

    auto cancel = std::make_shared<std::atomic<bool>>(false);
    QObject::connect(progress, &QProgressDialog::canceled, [cancel] { *cancel = true; });

    QPointer<QProgressDialog> dlg(progress);
    QPointer<QWidget> win(parent);
    QString target = exePath() + ".new";

    std::thread([=]
    {
        bool ok = false;
        QString error = "The download failed. Check your connection and try again.";
#ifdef _WIN32
        QFile file(target);
        if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        {
            int lastShown = -1;
            ok = httpGet(reinterpret_cast<const wchar_t*>(rel.url.utf16()), [&](const char* d, DWORD n, qint64 done)
            {
                if (*cancel || file.write(d, n) != n) return false;
                int permille = rel.size > 0 ? (int)std::min<qint64>(999, done * 1000 / rel.size) : 0;
                if (permille != lastShown)
                {
                    lastShown = permille;
                    QMetaObject::invokeMethod(qApp, [dlg, permille] { if (dlg) dlg->setValue(permille); });
                }
                return true;
            });
            file.close();
            if (ok && rel.size > 0 && QFileInfo(target).size() != rel.size)
            {
                ok = false;
                error = "The downloaded file is incomplete.";
            }
        }
        else
            error = "Couldn't write next to melonDS+.exe. Is the folder read-only?";
#endif
        if (!ok) QFile::remove(target);
        bool cancelled = *cancel;

        QMetaObject::invokeMethod(qApp, [=]
        {
            if (dlg) dlg->deleteLater();
            if (cancelled) return;
            if (!ok)
            {
                QMessageBox::warning(win, "Update - melonDS+", error);
                return;
            }

            QString swapError;
            if (!swapExe(target, swapError))
            {
                QFile::remove(target);
                QMessageBox::warning(win, "Update - melonDS+", swapError);
                return;
            }
            restart();
        });
    }).detach();
}

void offer(QWidget* parent, const Release& rel)
{
    QMessageBox box(parent);
    box.setWindowTitle("Update - melonDS+");
    box.setIcon(QMessageBox::Information);
    box.setText(QString("melonDS+ %1 is available (you have %2).").arg(rel.tag, "v" MELONDSPLUS_VERSION));
    box.setInformativeText("melonDS+ will close and reopen by itself. Save your game first.");
    if (!rel.notes.trimmed().isEmpty()) box.setDetailedText(rel.notes.trimmed());
    QPushButton* update = box.addButton("Update now", QMessageBox::AcceptRole);
    box.addButton("Later", QMessageBox::RejectRole);
    box.setDefaultButton(update);
    box.exec();

    if (box.clickedButton() == update)
        download(parent, rel);
}

}

void startup()
{
#ifdef _WIN32
    QByteArray pid = qgetenv("MELONDSPLUS_WAIT_PID");
    if (!pid.isEmpty())
    {
        qunsetenv("MELONDSPLUS_WAIT_PID");
        if (HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid.toULong()))
        {
            WaitForSingleObject(h, 15000);
            CloseHandle(h);
        }
    }
#endif
}

void check(QWidget* parent, bool manual)
{
#ifdef _WIN32
    // left behind by the previous update
    QFile::remove(exePath() + ".old");

    QPointer<QWidget> win(parent);
    std::thread([=]
    {
        Release rel;
        bool found = fetchLatest(rel);

        QMetaObject::invokeMethod(qApp, [=]
        {
            if (!win) return;
            if (found && Version(rel.tag).newerThan(Version(MELONDSPLUS_VERSION)))
                offer(win, rel);
            else if (manual && found)
                QMessageBox::information(win, "Update - melonDS+", QString("You have the latest version (v%1).").arg(MELONDSPLUS_VERSION));
            else if (manual)
                QMessageBox::warning(win, "Update - melonDS+", "Couldn't check for updates. Check your connection and try again.");
        });
    }).detach();
#else
    if (manual)
        QMessageBox::information(parent, "Update - melonDS+", "Updates are only automatic on Windows for now.");
#endif
}

}
