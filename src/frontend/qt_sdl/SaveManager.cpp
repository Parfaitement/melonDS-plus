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

#include <stdio.h>
#include <string.h>

#include <QSaveFile>
#include <QFile>
#include <QFileInfo>
#include <QDateTime>

#include "SaveManager.h"
#include "Platform.h"

using namespace melonDS;
using namespace melonDS::Platform;

// Save protection
//
// Stock melonDS opens the save with "wb" (which empties the file right away)
// and then writes it. If the process dies in between (crash on exit, power
// loss...), the .sav is left at 0 bytes. On the next boot melonDS sees an
// empty file, starts the game on a blank (all-0xFF) save, and the first
// write the game does during the intro copies that blank save over the file.
// Everything below makes sure a save file is never truncated in place and
// that the previous good version is always kept next to it.

static u32 SaveCountUsedBytes(const u8* data, u32 len)
{
    // bytes that are neither 0xFF (erased/blank flash) nor 0x00
    u32 n = 0;
    for (u32 i = 0; i < len; i++)
        if (data[i] != 0xFF && data[i] != 0x00) n++;
    return n;
}

static QByteArray ReadWholeFile(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return QByteArray();
    return f.readAll();
}

static bool WriteFileAtomic(const QString& path, const u8* data, u32 len)
{
    // QSaveFile writes to a temporary file and only replaces the target
    // once everything has been written and flushed to disk.
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return false;
    if (f.write((const char*)data, len) != (qint64)len)
    {
        f.cancelWriting();
        return false;
    }
    return f.commit();
}

static bool SaveWriteProtected(const std::string& spath, const u8* data, u32 len)
{
    QString path = QString::fromStdString(spath);

    if (len == 0)
    {
        // never replace a save with an empty file
        Log(LogLevel::Warn, "SaveManager: refusing to write an empty save to %s\n", spath.c_str());
        return false;
    }

    QByteArray old = ReadWholeFile(path);
    if (!old.isEmpty())
    {
        if (old.size() == (qsizetype)len && memcmp(old.constData(), data, len) == 0)
            return true; // nothing changed

        u32 oldused = SaveCountUsedBytes((const u8*)old.constData(), old.size());
        u32 newused = SaveCountUsedBytes(data, len);

        if (oldused > 4096 && newused < oldused / 4)
        {
            // The save is about to lose most of its content: either the game
            // really erased it, or melonDS is running on a blank save. Keep a
            // dated copy that nothing will ever overwrite, and leave .bak alone.
            QString stamp = QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss");
            QString keep = path + ".pre-erase-" + stamp + ".bak";
            WriteFileAtomic(keep, (const u8*)old.constData(), old.size());
            Log(LogLevel::Warn, "SaveManager: save %s is being mostly erased (%u -> %u used bytes), previous version kept in %s\n",
                spath.c_str(), oldused, newused, keep.toStdString().c_str());
        }
        else
        {
            // regular case: the version we are replacing becomes the .bak,
            // unless it is much poorer than the .bak already there (which
            // would mean the save was erased earlier: keep the good .bak)
            QByteArray bak = ReadWholeFile(path + ".bak");
            u32 bakused = SaveCountUsedBytes((const u8*)bak.constData(), bak.size());
            if (!(bakused > 4096 && oldused < bakused / 4))
                WriteFileAtomic(path + ".bak", (const u8*)old.constData(), old.size());
        }
    }

    if (!WriteFileAtomic(path, data, len))
    {
        Log(LogLevel::Error, "SaveManager: failed to write %s\n", spath.c_str());
        return false;
    }
    return true;
}

bool SaveLoadWithFallback(const std::string& spath, std::unique_ptr<u8[]>& data, u32& len, std::string& usedpath)
{
    // Used when a ROM is loaded: if the save file is empty (0 bytes) or
    // completely blank, but a .bak with real data exists, load the .bak
    // instead of booting the game on a blank save.
    QString path = QString::fromStdString(spath);
    QByteArray main = ReadWholeFile(path);
    usedpath = spath;

    u32 mainused = SaveCountUsedBytes((const u8*)main.constData(), main.size());
    if (QFileInfo::exists(path) && (main.isEmpty() || mainused == 0))
    {
        QByteArray bak = ReadWholeFile(path + ".bak");
        if (SaveCountUsedBytes((const u8*)bak.constData(), bak.size()) > 0)
        {
            Log(LogLevel::Warn, "SaveManager: %s is empty or blank, loading %s.bak instead\n", spath.c_str(), spath.c_str());
            main = bak;
            usedpath = spath + ".bak";
        }
    }

    if (main.isEmpty())
    {
        if (!QFileInfo::exists(path)) return false;
        len = 0;
        data = nullptr;
        return true;
    }

    len = main.size();
    data = std::make_unique<u8[]>(len);
    memcpy(data.get(), main.constData(), len);
    return true;
}

SaveManager::SaveManager(const std::string& path) : QThread()
{
    SecondaryBuffer = nullptr;
    SecondaryBufferLength = 0;
    SecondaryBufferLock = new QMutex();

    Running = false;

    Path = path;

    Buffer = nullptr;
    Length = 0;
    FlushRequested = false;

    FlushVersion = 0;
    PreviousFlushVersion = 0;
    TimeAtLastFlushRequest = 0;

    if (!path.empty())
    {
        Running = true;
        start();
    }
}

SaveManager::~SaveManager()
{
    if (Running)
    {
        Running = false;
        wait();
        // also write what the game saved in the last frames,
        // which stock melonDS dropped when closed right after a save
        CheckFlush();
        FlushSecondaryBuffer();
    }

    SecondaryBuffer = nullptr;

    delete SecondaryBufferLock;

    Buffer = nullptr;
}

std::string SaveManager::GetPath()
{
    return Path;
}

void SaveManager::SetPath(const std::string& path, bool reload)
{
    Path = path;

    if (reload)
    { // If we should load whatever file is at the new path...

        if (FileHandle* f = Platform::OpenFile(Path, FileMode::Read))
        {
            if (u32 length = Platform::FileLength(f); length != Length)
            { // If the new file is a different size, we need to re-allocate the buffer.
                Length = length;
                Buffer = std::make_unique<u8[]>(Length);
            }

            FileRead(Buffer.get(), 1, Length, f);
            CloseFile(f);
        }
    }
    else if (Buffer && Length)
        FlushRequested = true;  // with no data loaded yet, this used to write a 0-byte file
}

void SaveManager::RequestFlush(const u8* savedata, u32 savelen, u32 writeoffset, u32 writelen)
{
    if (Length != savelen)
    {
        Length = savelen;
        Buffer = std::make_unique<u8[]>(Length);

        memcpy(Buffer.get(), savedata, Length);
    }
    else
    {
        if ((writeoffset+writelen) > savelen)
        {
            u32 len = savelen - writeoffset;
            memcpy(&Buffer[writeoffset], &savedata[writeoffset], len);
            len = writelen - len;
            if (len > savelen) len = savelen;
            memcpy(&Buffer[0], &savedata[0], len);
        }
        else
        {
            memcpy(&Buffer[writeoffset], &savedata[writeoffset], writelen);
        }
    }

    FlushRequested = true;
}

void SaveManager::CheckFlush()
{
    if (!FlushRequested) return;
    if (!Buffer || !Length) { FlushRequested = false; return; }

    SecondaryBufferLock->lock();

    Log(LogLevel::Info, "SaveManager: Flush requested\n");

    if (SecondaryBufferLength != Length)
    {
        SecondaryBufferLength = Length;
        SecondaryBuffer = std::make_unique<u8[]>(SecondaryBufferLength);
    }

    memcpy(SecondaryBuffer.get(), Buffer.get(), Length);

    FlushRequested = false;
    FlushVersion++;
    TimeAtLastFlushRequest = time(nullptr);

    SecondaryBufferLock->unlock();
}

void SaveManager::run()
{
    for (;;)
    {
        QThread::msleep(100);

        if (!Running) return;

        // We debounce for two seconds after last flush request to ensure that writing has finished.
        if (TimeAtLastFlushRequest == 0 || difftime(time(nullptr), TimeAtLastFlushRequest) < 2)
        {
            continue;
        }

        FlushSecondaryBuffer();
    }
}

void SaveManager::FlushSecondaryBuffer(u8* dst, u32 dstLength)
{
    if (!SecondaryBuffer) return;

    // When flushing to a file, there's no point in re-writing the exact same data.
    if (!dst && !NeedsFlush()) return;
    // When flushing to memory, we don't know if dst already has any data so we only check that we CAN flush.
    if (dst && dstLength < SecondaryBufferLength) return;

    SecondaryBufferLock->lock();
    if (dst)
    {
        memcpy(dst, SecondaryBuffer.get(), SecondaryBufferLength);
    }
    else
    {
        if (SaveWriteProtected(Path, SecondaryBuffer.get(), SecondaryBufferLength))
            Log(LogLevel::Info, "SaveManager: Wrote %u bytes to %s\n", SecondaryBufferLength, Path.c_str());
    }
    PreviousFlushVersion = FlushVersion;
    TimeAtLastFlushRequest = 0;
    SecondaryBufferLock->unlock();
}

bool SaveManager::NeedsFlush()
{
    return FlushVersion != PreviousFlushVersion;
}
