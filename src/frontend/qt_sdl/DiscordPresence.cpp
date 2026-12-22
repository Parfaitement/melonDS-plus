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

#include "DiscordPresence.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#endif

namespace DiscordPresence
{

// Discord application "melonDS+" (its name is what Discord shows after "Playing")
static const char* kClientID = "1584001147155513407";

namespace
{

struct State
{
    bool enabled = true;
    bool inGame = false;
    QString game;
    qint64 start = 0;
};

std::mutex lock;
std::condition_variable wake;
State wanted;
int wantedRev = 0;
bool quit = false;
std::thread worker;

#ifdef _WIN32

class Pipe
{
public:
    ~Pipe() { close(); }

    bool open()
    {
        for (int i = 0; i < 10; i++)
        {
            wchar_t name[64];
            swprintf(name, 64, L"\\\\.\\pipe\\discord-ipc-%d", i);
            h = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            if (h != INVALID_HANDLE_VALUE) return true;
        }
        return false;
    }

    void close()
    {
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        h = INVALID_HANDLE_VALUE;
    }

    bool isOpen() const { return h != INVALID_HANDLE_VALUE; }

    bool send(quint32 op, const QJsonObject& obj)
    {
        QByteArray json = QJsonDocument(obj).toJson(QJsonDocument::Compact);
        QByteArray frame(8, 0);
        quint32 len = json.size();
        memcpy(frame.data(), &op, 4);
        memcpy(frame.data() + 4, &len, 4);
        frame += json;

        DWORD written = 0;
        if (!WriteFile(h, frame.constData(), frame.size(), &written, nullptr) || written != (DWORD)frame.size())
        {
            close();
            return false;
        }
        return true;
    }

    // read whatever Discord sent back, without ever blocking;
    // returns false if the pipe broke or Discord closed the connection
    bool drain(int waitMs)
    {
        auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(waitMs);
        bool gotAny = false;
        for (;;)
        {
            DWORD avail = 0;
            if (!PeekNamedPipe(h, nullptr, 0, nullptr, &avail, nullptr))
            {
                close();
                return false;
            }
            if (avail >= 8)
            {
                quint32 hdr[2];
                DWORD got = 0;
                if (!ReadFile(h, hdr, 8, &got, nullptr) || got != 8) { close(); return false; }
                QByteArray body(hdr[1], 0);
                if (hdr[1] && (!ReadFile(h, body.data(), hdr[1], &got, nullptr) || got != hdr[1])) { close(); return false; }
                if (hdr[0] == 2) { close(); return false; } // CLOSE: bad client id, etc.
                gotAny = true;
                continue;
            }
            if (gotAny || std::chrono::steady_clock::now() >= until) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }

private:
    HANDLE h = INVALID_HANDLE_VALUE;
};

QJsonObject activityCommand(const State& s, int nonce)
{
    QJsonObject args;
    args["pid"] = (qint64)GetCurrentProcessId();

    if (s.enabled)
    {
        QJsonObject act;
        act["details"] = s.inGame ? s.game.left(128) : QString("In the menus");
        act["timestamps"] = QJsonObject{{"start", s.start}};
        act["assets"] = QJsonObject{{"large_image", "logo"}, {"large_text", "melonDS+"}};
        args["activity"] = act;
    }

    QJsonObject cmd;
    cmd["cmd"] = "SET_ACTIVITY";
    cmd["args"] = args;
    cmd["nonce"] = QString::number(nonce);
    return cmd;
}

void run()
{
    Pipe pipe;
    int sentRev = -1, seenRev = -1;
    int nonce = 0;
    auto nextTry = std::chrono::steady_clock::now();

    std::unique_lock<std::mutex> lk(lock);
    for (;;)
    {
        wake.wait_for(lk, std::chrono::seconds(pipe.isOpen() ? 30 : 5),
                      [&] { return quit || wantedRev != seenRev; });
        if (quit) break;

        State s = wanted;
        int rev = seenRev = wantedRev;
        bool show = s.enabled;
        lk.unlock();

        if (!pipe.isOpen() && show && std::chrono::steady_clock::now() >= nextTry)
        {
            nextTry = std::chrono::steady_clock::now() + std::chrono::seconds(15);
            if (pipe.open())
            {
                if (pipe.send(0, QJsonObject{{"v", 1}, {"client_id", kClientID}}))
                    pipe.drain(2000);
                sentRev = -1;
            }
        }

        if (pipe.isOpen())
        {
            if (rev != sentRev)
            {
                if (pipe.send(1, activityCommand(s, ++nonce)))
                    sentRev = rev;
                pipe.drain(500);
            }
            else
                pipe.drain(0); // notices a closed Discord, so we reconnect later

            // nothing left to show: hang up, so Discord drops us right away
            if (!show && pipe.isOpen()) pipe.close();
        }

        lk.lock();
    }

    if (pipe.isOpen())
    {
        State none;
        none.enabled = false;
        pipe.send(1, activityCommand(none, ++nonce));
        pipe.drain(200);
    }
}

#endif

void update(const std::function<void(State&)>& change)
{
#ifdef _WIN32
    if (!kClientID[0]) return;

    std::lock_guard<std::mutex> lk(lock);
    change(wanted);
    wantedRev++;
    if (!worker.joinable())
    {
        quit = false;
        worker = std::thread(run);
    }
    wake.notify_all();
#endif
}

}

void setEnabled(bool enabled)
{
    qint64 now = QDateTime::currentSecsSinceEpoch();
    update([&](State& s)
    {
        if (!s.start) s.start = now;
        s.enabled = enabled;
    });
}

void setGame(const QString& game)
{
    qint64 now = QDateTime::currentSecsSinceEpoch();
    update([&](State& s)
    {
        if (!s.inGame || s.game != game) s.start = now;
        s.inGame = true;
        s.game = game;
    });
}

void clearGame()
{
    qint64 now = QDateTime::currentSecsSinceEpoch();
    update([&](State& s)
    {
        if (s.inGame || !s.start) s.start = now;
        s.inGame = false;
    });
}

void shutdown()
{
    {
        std::lock_guard<std::mutex> lk(lock);
        if (!worker.joinable()) return;
        quit = true;
        wake.notify_all();
    }
    worker.join();
}

}
