/******************************************************************************\
 * Dream, MDI input for the transmitter. See MDISource.h.
 *
 * This program is free software; you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free Software
 * Foundation; either version 2 of the License, or (at your option) any later
 * version.
\******************************************************************************/

#include "MDISource.h"
#include "PacketSourceFile.h"
#include "PacketSocket.h"
#include <iostream>
#include <chrono>
#include <thread>
#include <cstdlib>
#include <cstdio>

using namespace std;

/* CVector::operator=() does not take over the size, copy it properly */
static void CopyBits(CVector<_BINARY>& dst, CVector<_BINARY>& src)
{
    const int n = src.Size();
    dst.Init(n);
    for (int i = 0; i < n; i++)
        dst[i] = src[i];
}

CMDISource::CMDISource()
    : strOrigin(), source(nullptr), Pft(), queue(), TagPacketDecoder(), DummyParam(),
      bHasFAC(false), bHasSDC(false), bHasRobMode(false), eRobMode(RM_ROBUSTNESS_MODE_B),
      iDlfc(0), bHaveLast(false), iLastDlfc(0), vecbiFAC(), vecbiSDC(),
      ulFrames(0), ulLost(0), ulDuplicates(0), ulErrors(0), ulTimeouts(0)
{
    for (int i = 0; i < MAX_NUM_STREAMS; i++)
        iStreamBits[i] = 0;
    TagPacketDecoder.SetParameterPtr(&DummyParam);
}

CMDISource::~CMDISource()
{
    Close();
}

bool CMDISource::Open(const string& str)
{
    Close();
    strOrigin = str;
    /* a file first, then a socket, like the receiver does */
    source = new CPacketSourceFile;
    bool bOK = source->SetOrigin(str);
    if (!bOK) {
        delete source;
        source = new CPacketSocketNative;
        bOK = source->SetOrigin(str);
    }
    if (!bOK) {
        delete source;
        source = nullptr;
        return false;
    }
    source->SetPacketSink(this);
    bHaveLast = false;
    ulFrames = ulLost = ulDuplicates = ulErrors = ulTimeouts = 0;
    return true;
}

void CMDISource::Close()
{
    if (source != nullptr) {
        source->ResetPacketSink();
        delete source;
        source = nullptr;
    }
}

void CMDISource::SendPacket(const vector<_BYTE>& vecbydata, uint32_t, uint16_t)
{
    if (vecbydata.empty())
        return;
    if (vecbydata[0] == 'P') { /* PFT fragment */
        vector<_BYTE> vecOut;
        if (Pft.DecodePFTPacket(vecbydata, vecOut))
            queue.Put(vecOut);
    } else
        queue.Put(vecbydata);
}

bool CMDISource::NextFrame()
{
    if (source == nullptr)
        return false;
    for (;;) {
        vector<_BYTE> vecbydata;
        /* Wait up to a second for a packet. The sockets are not blocking and, in a build without
           Qt (the console program), CMDIInBuffer::Get() does not wait at all, so poll with a
           short sleep ourselves. */
        const auto tStart = std::chrono::steady_clock::now();
        for (;;) {
            source->poll();
            queue.Get(vecbydata);
            if (!vecbydata.empty())
                break;
            if (std::chrono::steady_clock::now() - tStart > std::chrono::seconds(1))
                break;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        if (vecbydata.empty()) {
            ulTimeouts++;
            return false;
        }
        CVectorEx<_BINARY> vecbiAF;
        vecbiAF.Init(int(vecbydata.size()) * SIZEOF__BYTE);
        vecbiAF.ResetBitAccess();
        for (size_t i = 0; i < vecbydata.size(); i++)
            vecbiAF.Enqueue(vecbydata[i], SIZEOF__BYTE);

        CTagPacketDecoder::Error err = TagPacketDecoder.DecodeAFPacket(vecbiAF);
        if (err != CTagPacketDecoder::E_OK) {
            ulErrors++;
            continue;
        }
        /* the same logical frame, or an older one which came late: not interesting */
        if (TagPacketDecoder.TagItemDecoderLoFrCnt.IsReady()) {
            const uint32_t dlfc = TagPacketDecoder.TagItemDecoderLoFrCnt.dlfc;
            if (bHaveLast) {
                if (dlfc == iLastDlfc) {
                    ulDuplicates++;
                    continue;
                }
                if (dlfc < iLastDlfc && (iLastDlfc - dlfc) < 10) {
                    ulDuplicates++;
                    continue;
                }
                if (dlfc > iLastDlfc && dlfc - iLastDlfc > 1)
                    ulLost += dlfc - iLastDlfc - 1;
            }
            iDlfc = dlfc;
            iLastDlfc = dlfc;
            bHaveLast = true;
        }
        break;
    }

    bHasRobMode = TagPacketDecoder.TagItemDecoderRobMod.IsReady();
    if (bHasRobMode)
        eRobMode = TagPacketDecoder.TagItemDecoderRobMod.eRobMode;

    CVector<_BINARY>& vecbiF = TagPacketDecoder.TagItemDecoderFAC.vecbidata;
    bHasFAC = TagPacketDecoder.TagItemDecoderFAC.IsReady() && vecbiF.Size() >= NUM_FAC_BITS_PER_BLOCK;
    if (bHasFAC) {
        vecbiFAC.Init(NUM_FAC_BITS_PER_BLOCK);
        vecbiFAC.ResetBitAccess();
        vecbiF.ResetBitAccess();
        for (int i = 0; i < NUM_FAC_BITS_PER_BLOCK / SIZEOF__BYTE; i++)
            vecbiFAC.Enqueue(vecbiF.Separate(SIZEOF__BYTE), SIZEOF__BYTE);
    }

    CVector<_BINARY>& vecbiS = TagPacketDecoder.TagItemDecoderSDC.vecbidata;
    const int iSDCBits = vecbiS.Size();
    bHasSDC = TagPacketDecoder.TagItemDecoderSDC.IsReady() && iSDCBits > 0;
    if (bHasSDC) {
        vecbiSDC.Init(iSDCBits);
        vecbiSDC.ResetBitAccess();
        vecbiS.ResetBitAccess();
        for (int i = 0; i < iSDCBits; i++)
            vecbiSDC.Enqueue(vecbiS.Separate(1), 1);
    }

    for (int s = 0; s < MAX_NUM_STREAMS; s++) {
        CVector<_BINARY>& vecbiStr = TagPacketDecoder.TagItemDecoderStr[s].vecbidata;
        const int iBits = vecbiStr.Size();
        iStreamBits[s] = iBits;
        if (iBits > 0) {
            vecbiStream[s].Init(iBits);
            vecbiStream[s].ResetBitAccess();
            vecbiStr.ResetBitAccess();
            for (int i = 0; i < iBits / SIZEOF__BYTE; i++)
                vecbiStream[s].Enqueue(vecbiStr.Separate(SIZEOF__BYTE), SIZEOF__BYTE);
        }
    }
    ulFrames++;
    return true;
}

/* CMDIFeeder ****************************************************************/

bool CMDIFeeder::Fetch()
{
    Frame f;
    f.bHasFAC = f.bHasSDC = false;
    for (int i = 0; i < MAX_NUM_STREAMS; i++)
        f.iStreamBits[i] = 0;
    if (pSource->NextFrame()) {
        f.bHasFAC = pSource->HasFAC();
        if (f.bHasFAC)
            CopyBits(f.vecbiFAC, pSource->FAC());
        f.bHasSDC = pSource->HasSDC();
        if (f.bHasSDC)
            CopyBits(f.vecbiSDC, pSource->SDC());
        for (int s = 0; s < MAX_NUM_STREAMS; s++) {
            f.iStreamBits[s] = pSource->NumStreamBits(s);
            if (f.iStreamBits[s] > 0)
                CopyBits(f.vecbiStream[s], pSource->Stream(s));
        }
        queue.push_back(f);
        return true;
    }
    /* nothing arrived in time: keep the transmitter going with the last FAC and an empty MSC */
    iUnderruns++;
    cerr << "MDI: no frame from the content server, underrun " << iUnderruns << " (frame " << (iBase + queue.size()) << ")" << endl;
    f.bHasFAC = bHaveFAC;
    if (bHaveFAC)
        CopyBits(f.vecbiFAC, vecbiLastFAC);
    queue.push_back(f);
    return false;
}

CMDIFeeder::Frame& CMDIFeeder::Get(size_t iIndex)
{
    while (iIndex >= iBase + queue.size())
        Fetch();
    return queue[iIndex - iBase];
}

void CMDIFeeder::Trim()
{
    size_t iKeep = iPosFAC < iPosMSC ? iPosFAC : iPosMSC;
    if (iPosSDC < iKeep)
        iKeep = iPosSDC;
    while (iBase < iKeep && !queue.empty()) {
        queue.pop_front();
        iBase++;
    }
}

bool CMDIFeeder::Prepare()
{
    Rewind();
    /* the transmitter starts a super frame with the FAC and the SDC of the first frame: wait for
       a logical frame which has the SDC, that is the first of a super frame */
    for (int i = 0; i < 60; i++) {
        if (!pSource->NextFrame())
            continue;
        if (pSource->HasFAC() && pSource->HasSDC()) {
            Frame f;
            f.bHasFAC = true;
            CopyBits(f.vecbiFAC, pSource->FAC());
            f.bHasSDC = true;
            CopyBits(f.vecbiSDC, pSource->SDC());
            for (int s = 0; s < MAX_NUM_STREAMS; s++) {
                f.iStreamBits[s] = pSource->NumStreamBits(s);
                if (f.iStreamBits[s] > 0)
                    CopyBits(f.vecbiStream[s], pSource->Stream(s));
            }
            queue.push_back(f);
            CopyBits(vecbiLastFAC, f.vecbiFAC);
            bHaveFAC = true;
            return true;
        }
    }
    return false;
}

void CMDIFeeder::GetFAC(CVector<_BINARY>& vecbiOut)
{
    Frame& f = Get(iPosFAC);
    if (f.bHasFAC) {
        vecbiOut.ResetBitAccess();
        f.vecbiFAC.ResetBitAccess();
        for (int i = 0; i < NUM_FAC_BITS_PER_BLOCK / SIZEOF__BYTE; i++)
            vecbiOut.Enqueue(f.vecbiFAC.Separate(SIZEOF__BYTE), SIZEOF__BYTE);
        CopyBits(vecbiLastFAC, f.vecbiFAC);
        bHaveFAC = true;
    }
    iPosFAC++;
    iFramesSent++;
    Trim();
}

void CMDIFeeder::GetSDC(CVector<_BINARY>& vecbiOut, int iNumBits)
{
    /* The SDC of the next super frame: the next logical frame which has one. It is asked for
       before the first frame of the super frame is, so it can not be taken from the frame of the
       last FAC. */
    for (int i = 0; i < iNumBits; i++)
        vecbiOut[i] = 0;
    for (int tries = 0; tries < 8; tries++) {
        Frame& f = Get(iPosSDC);
        iPosSDC++;
        if (!f.bHasSDC)
            continue;
        const int iHave = f.vecbiSDC.Size();
        if (iHave > iNumBits)
            cerr << "MDI: the SDC has " << iHave << " bits, the channel has room for " << iNumBits << endl;
        vecbiOut.ResetBitAccess();
        f.vecbiSDC.ResetBitAccess();
        const int n = iHave < iNumBits ? iHave : iNumBits;
        for (int i = 0; i < n; i++)
            vecbiOut.Enqueue(f.vecbiSDC.Separate(1), 1);
        break;
    }
    Trim();
}

void CMDIFeeder::GetMSC(CVector<_BINARY>& vecbiOut, CParameter& Parameters)
{
    Frame& f = Get(iPosMSC);
    const int iTotal = vecbiOut.Size();
    for (int i = 0; i < iTotal; i++)
        vecbiOut[i] = 0;
    int iPos = 0;
    /* part A of all streams, then part B of all streams */
    for (int part = 0; part < 2; part++) {
        for (int s = 0; s < MAX_NUM_STREAMS; s++) {
            const int iLenA = Parameters.Stream[s].iLenPartA * SIZEOF__BYTE;
            const int iLenB = Parameters.Stream[s].iLenPartB * SIZEOF__BYTE;
            const int iFrom = part == 0 ? 0 : iLenA;
            const int iLen = part == 0 ? iLenA : iLenB;
            if (iLen <= 0)
                continue;
            if (iPos + iLen > iTotal)
                break;
            if (f.iStreamBits[s] >= iFrom + iLen) {
                /* bit access in whole bytes */
                CVector<_BINARY>& vecbiStr = f.vecbiStream[s];
                vecbiStr.ResetBitAccess();
                for (int i = 0; i < iFrom / SIZEOF__BYTE; i++)
                    vecbiStr.Separate(SIZEOF__BYTE);
                vecbiOut.ResetBitAccess();
                for (int i = 0; i < iPos / SIZEOF__BYTE; i++)
                    vecbiOut.Separate(SIZEOF__BYTE);
                for (int i = 0; i < iLen / SIZEOF__BYTE; i++)
                    vecbiOut.Enqueue(vecbiStr.Separate(SIZEOF__BYTE), SIZEOF__BYTE);
            }
            iPos += iLen;
        }
    }
    iPosMSC++;
    Trim();
}

void CMDIMSCSource::InitInternal(CParameter& Parameters)
{
    int iBytes = 0;
    for (int s = 0; s < MAX_NUM_STREAMS; s++)
        iBytes += Parameters.Stream[s].iLenPartA + Parameters.Stream[s].iLenPartB;
    iOutputBlockSize = iBits > iBytes * SIZEOF__BYTE ? iBits : iBytes * SIZEOF__BYTE;
}
