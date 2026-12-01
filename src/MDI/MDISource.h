/******************************************************************************\
 * Dream, MDI input for the transmitter ("modulator mode", --mdiin).
 *
 * Reads the MDI of a content server (DCP: AF and PFT packets over UDP, TCP or from a
 * file) and hands the FAC, SDC and MSC streams of every 400 ms logical frame to the
 * transmitter, which does the channel coding and the OFDM modulation. See
 * docs/MDI-INPUT-DESIGN.md.
 *
 * This program is free software; you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free Software
 * Foundation; either version 2 of the License, or (at your option) any later
 * version.
\******************************************************************************/

#ifndef MDI_SOURCE_H_INCLUDED
#define MDI_SOURCE_H_INCLUDED

#include "../GlobalDefinitions.h"
#include "../util/Vector.h"
#include "../util/Modul.h"
#include "../Parameter.h"
#include "PacketInOut.h"
#include "Pft.h"
#include "TagPacketDecoderMDI.h"
#include <string>
#include <vector>
#include <deque>
#include <chrono>
#include <thread>
#include <mutex>
#include <atomic>
#include <utility>
#include <functional>

class CMDISource : public CPacketSink
{
public:
    CMDISource();
    virtual ~CMDISource();

    /* origin: file, or [[interface:]group:]port for UDP, "-" for TCP, see CPacketSocketNative */
    bool Open(const std::string& strOrigin);
    void Close();
    bool IsOpen() const { return source != nullptr; }
    const std::string& Origin() const { return strOrigin; }

    /* Wait (up to about a second) for the next new logical frame. False when nothing came. */
    bool NextFrame();

    /* the frame read by NextFrame() */
    bool HasFAC() const { return bHasFAC; }
    bool HasSDC() const { return bHasSDC; }
    bool HasRobMode() const { return bHasRobMode; }
    ERobMode RobMode() const { return eRobMode; }
    uint32_t FrameCount() const { return iDlfc; }
    /* when the packet which completed the frame arrived */
    std::chrono::steady_clock::time_point Arrived() const { return tArrived; }
    /* FAC: 72 bits, SDC: the bits of the SDC block (including the AFS index and the CRC) */
    CVector<_BINARY>& FAC() { return vecbiFAC; }
    CVector<_BINARY>& SDC() { return vecbiSDC; }
    /* the bits of the stream (part A, then part B) as sent by the content server */
    CVector<_BINARY>& Stream(int i) { return vecbiStream[i]; }
    int NumStreamBits(int i) const { return iStreamBits[i]; }
    CTagPacketDecoderMDI& Decoder() { return TagPacketDecoder; }

    /* statistics */
    unsigned long Frames() const { return ulFrames; }
    unsigned long Lost() const { return ulLost; }
    unsigned long Duplicates() const { return ulDuplicates; }
    unsigned long Errors() const { return ulErrors; }
    unsigned long Timeouts() const { return ulTimeouts; }
    /* packets received and not yet read: grows when the transmitter's sample clock is slower
       than the content server's */
    size_t Backlog();
    /* a network source: packets are read by a thread as they come, so their arrival times are
       real (a file is read when a frame is wanted) */
    bool IsRealTime() const { return bSocket; }

    /* CPacketSink */
    virtual void SendPacket(const std::vector<_BYTE>& vecbydata, uint32_t addr = 0, uint16_t port = 0);
    virtual bool SetDestination(const std::string&) { return false; }
    virtual bool GetDestination(std::string&) { return false; }

private:
    std::string strOrigin;
    CPacketSource* source;
    CPft Pft;
    /* packets with their arrival time. A thread reads the socket every millisecond: when the
       transmitter only read it when it wanted a frame, the arrival times were the times it
       asked, and the latency could not be measured. std::mutex, as CMutex does nothing in the
       console build. */
    std::mutex mtxPackets;
    std::deque<std::pair<std::vector<_BYTE>, std::chrono::steady_clock::time_point>> packets;
    std::thread rxThread;
    std::atomic<bool> bStopRx;
    bool bSocket;
    CTagPacketDecoderMDI TagPacketDecoder;
    CParameter DummyParam; /* the RSCI tag decoders want a parameter object to write to */

    bool bHasFAC, bHasSDC, bHasRobMode;
    ERobMode eRobMode;
    uint32_t iDlfc;
    std::chrono::steady_clock::time_point tArrived;
    bool bHaveLast;
    uint32_t iLastDlfc;
    CVector<_BINARY> vecbiFAC;
    CVector<_BINARY> vecbiSDC;
    CVector<_BINARY> vecbiStream[MAX_NUM_STREAMS];
    int iStreamBits[MAX_NUM_STREAMS];

    unsigned long ulFrames, ulLost, ulDuplicates, ulErrors, ulTimeouts;
};

/* The three sources of the transmit chain which are replaced in MDI mode. They are output
   driven like the generators they replace: the cell mapping asks for the FAC of a frame,
   the MLC encoder for the MSC of a frame and, once per super frame, for the SDC. */
class CMDIFeeder
{
public:
    CMDIFeeder() : pSource(nullptr), queue(), iBase(0), iPosFAC(0), iPosMSC(0), iPosSDC(0),
        bHaveFAC(false), iFramesSent(0), iUnderruns(0), iBufferFrames(3), bLatency(false),
        rLatency(0), rLatencyFilt(0), rIntegral(0), rRateOffset(0) {}
    void SetSource(CMDISource* p) { pSource = p; }
    CMDISource* Source() { return pSource; }

    /* Wait for the frame to start with (the first of a super frame, which carries the SDC) */
    bool Prepare();
    void Rewind() { queue.clear(); iBase = iPosFAC = iPosMSC = iPosSDC = 0; bHaveFAC = false;
                    bLatency = false; rLatency = rLatencyFilt = rIntegral = rRateOffset = 0; }

    /* Jitter buffer and rate lock. The transmitter starts with iBufferFrames logical frames
       (400 ms each) in hand and then keeps the time between the arrival of a frame and its use
       at that value: the sample clock of the sound card (or of the radio which reads the
       samples) is not the clock of the content server, so the output is resampled by
       1 + RateOffset(), which the latency steers. */
    void SetBufferFrames(int n) { iBufferFrames = n < 1 ? 1 : n; }
    /* output made but not sent yet (seconds), added to the measured latency */
    void SetOutputBacklog(std::function<_REAL()> f) { outputBacklog = f; }
    int BufferFrames() const { return iBufferFrames; }
    _REAL RateOffset() const { return rRateOffset; }
    /* the last measured latency and the filtered one, in seconds; false before the first frame */
    bool Latency(_REAL& rNow, _REAL& rFiltered) const { rNow = rLatency; rFiltered = rLatencyFilt; return bLatency; }
    /* the latency the loop holds, taken once the start has settled (20 to 60 s); until then
       the latency measured so far, and LatencyLocked() is false */
    _REAL LatencyTarget() const { return rLatencyTarget; }
    bool LatencyLocked() const { return bLatencyLocked; }

    void GetFAC(CVector<_BINARY>& vecbiOut);
    void GetSDC(CVector<_BINARY>& vecbiOut, int iNumBits);
    /* all streams in the order of the MSC: part A of every stream, then part B of every stream */
    void GetMSC(CVector<_BINARY>& vecbiOut, CParameter& Parameters);

    unsigned long FramesSent() const { return iFramesSent; }
    unsigned long Underruns() const { return iUnderruns; }
    /* frames read from the content server and not yet sent */
    size_t Queued() const { return queue.size(); }

private:
    /* a logical frame (400 ms) of the content server. The FAC, the SDC and the MSC are asked
       for by different modules, which are not at the same frame at the same moment (the
       interleaver asks for the MSC ahead of the FAC), so every one has its own position */
    struct Frame {
        bool bHasFAC, bHasSDC;
        CVector<_BINARY> vecbiFAC, vecbiSDC;
        CVector<_BINARY> vecbiStream[MAX_NUM_STREAMS];
        int iStreamBits[MAX_NUM_STREAMS];
        bool bArrived; /* false for the frames made up when nothing came */
        std::chrono::steady_clock::time_point tArrived;
    };
    bool Fetch();
    void UpdateRate(const Frame& f);
    Frame& Get(size_t iIndex);
    void Trim();

    CMDISource* pSource;
    std::deque<Frame> queue;
    size_t iBase;      /* the number of the first frame in the queue */
    size_t iPosFAC, iPosMSC, iPosSDC;
    bool bHaveFAC;
    unsigned long iFramesSent, iUnderruns;
    CVector<_BINARY> vecbiLastFAC;
    int iBufferFrames;
    std::function<_REAL()> outputBacklog;
    bool bLatency;
    bool bLatencyLocked = false;
    int iLatencyFrames = 0;
    _REAL rLatencyTarget = 0, rLatencyCheck = 0;
    _REAL rLatency, rLatencyFilt, rIntegral, rRateOffset;
};

class CMDIFACSource : public CTransmitterModul<_BINARY, _BINARY>
{
public:
    CMDIFACSource() : pFeeder(nullptr) {}
    void SetFeeder(CMDIFeeder* p) { pFeeder = p; }
protected:
    virtual void InitInternal(CParameter&) { iOutputBlockSize = NUM_FAC_BITS_PER_BLOCK; }
    virtual void ProcessDataInternal(CParameter&) { pFeeder->GetFAC(*pvecOutputData); }
    CMDIFeeder* pFeeder;
};

class CMDISDCSource : public CTransmitterModul<_BINARY, _BINARY>
{
public:
    CMDISDCSource() : pFeeder(nullptr) {}
    void SetFeeder(CMDIFeeder* p) { pFeeder = p; }
protected:
    virtual void InitInternal(CParameter& P) { iOutputBlockSize = P.iNumSDCBitsPerSFrame; }
    virtual void ProcessDataInternal(CParameter&) { pFeeder->GetSDC(*pvecOutputData, iOutputBlockSize); }
    CMDIFeeder* pFeeder;
};

class CMDIMSCSource : public CTransmitterModul<_BINARY, _BINARY>
{
public:
    CMDIMSCSource() : pFeeder(nullptr), iBits(0) {}
    /* the size of a frame of the MSC in bits, as the MLC encoder wants it (not always a whole
       number of bytes: the last bits are zero) */
    void SetBits(int i) { iBits = i; }
    void SetFeeder(CMDIFeeder* p) { pFeeder = p; }
protected:
    virtual void InitInternal(CParameter& P);
    virtual void ProcessDataInternal(CParameter& P) { pFeeder->GetMSC(*pvecOutputData, P); }
    CMDIFeeder* pFeeder;
    int iBits;
};

#endif
