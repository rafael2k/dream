/******************************************************************************\
 * BBC and Technische Universitaet Darmstadt, Institut fuer Nachrichtentechnik
 * Copyright (c) 2001-2019
 *
 * Author(s):
 * Volker Fischer, Julian Cable
 *
 * Description:
 *
 *
 ******************************************************************************
 *
 * This program is free software; you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free Software
 * Foundation; either version 2 of the License, or (at your option) any later
 * version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 * FOR A PARTICULAR PURPOSE. See the GNU General Public License for more
 * details.
 *
 * You should have received a copy of the GNU General Public License along with
 * this program; if not, write to the Free Software Foundation, Inc.,
 * 59 Temple Place, Suite 330, Boston, MA 02111-1307 USA
 *
\******************************************************************************/

#ifndef CTRANSMITDATA_H
#define CTRANSMITDATA_H

#include "util/Modul.h"
#include "sound/soundinterface.h"
#include "util/Utilities.h"
#include "resample/Resample.h"
#include <functional>
#include <vector>
#ifdef QT_MULTIMEDIA_LIB
# include <QIODevice>
#endif

class CTransmitData : public CTransmitterModul<_COMPLEX, _COMPLEX>
{
public:
    enum EOutFormat {OF_REAL_VAL /* real valued */, OF_IQ_POS,
                     OF_IQ_NEG /* I / Q */, OF_EP /* envelope / phase */
                    };

    CTransmitData();

    virtual ~CTransmitData();

    void SetIQOutput(const EOutFormat eFormat) {
        eOutputFormat = eFormat;
    }
    EOutFormat GetIQOutput() {
        return eOutputFormat;
    }

    void SetAmplifiedOutput(bool bEnable) {
        bAmplified = bEnable;
    }
    bool GetAmplifiedOutput() {
        return bAmplified;
    }

    void SetHighQualityIQ(bool bEnable) {
        bHighQualityIQ = bEnable;
    }
    bool GetHighQualityIQ() {
        return bHighQualityIQ;
    }

    void SetCarOffset(const CReal rNewCarOffset)
    {
        rDefCarOffset = rNewCarOffset;
    }

    void SetSoundInterface(CSoundOutInterface* device) { pSound = device; }
    void Stop() { if (pSound != nullptr) pSound->Close(); }
    std::string GetSoundInterfaceVersion() { return pSound->GetVersion(); }

    void SetWriteToFile(const std::string strNFN)
    {
        strOutFileName = strNFN;
        bUseSoundcard = false;
    }

    void FlushData();

    /* MDI input: the output is resampled by 1 + rate() (a few hundred ppm at most) so the
       transmitter follows the clock of the content server, see CMDIFeeder::UpdateRate */
    void SetRateSource(std::function<_REAL()> rate) { rateSource = rate; }
    /* MDI input to a program which reads the samples (radiod): it writes its input at the
       rate of its own sample clock, so read as many samples as are written, which paces the
       transmitter like the audio input does in the normal mode. nullptr: no pacing (a sound
       card output paces by itself, the write blocks). */
    void SetPaceInput(CSoundInInterface* p) { pPaceIn = p; }
    /* the resampled samples which wait for a whole block to be sent, in seconds: output time
       already made, which the rate lock adds to the latency it measures */
    _REAL ResampledBacklog() const { return iSampleRate > 0 ? _REAL(vecsResFifo.size() / 2) / _REAL(iSampleRate) : 0; }
    /* number of complete DRM frames written so far */
    int GetFramesWritten() const { return iFramesWritten; }

protected:
    FILE*			pFileTransmitter;
    CSoundOutInterface*	pSound;
    std::string     soundDevice;
    CVector<short>	vecsDataOut;
    int				iBlockCnt;
    int				iFramesWritten = 0;
    int				iNumBlocks;
    EOutFormat		eOutputFormat;

    CDRMBandpassFilt	BPFilter;
    CReal			rDefCarOffset;

    CReal			rNormFactor;

    int				iBigBlockSize;

    std::string		strOutFileName;
    bool			bUseSoundcard;
    int				iSampleRate;

    bool			bAmplified;
    bool			bHighQualityIQ;
    CVector<_REAL>	vecrReHist;

    void HilbertFilt(_COMPLEX& vecData);
    void WriteOut();
    void SendBlock(CVector<short>& vecsOut);

    std::function<_REAL()> rateSource;
    CSoundInInterface* pPaceIn = nullptr;
    bool bPaceFlush = false; /* the input which waited before the first block is thrown away */
    CParameter* pParameters = nullptr;
    CResample ResampleI, ResampleQ;
    CVector<_REAL> vecrResInI, vecrResInQ, vecrResOutI, vecrResOutQ;
    std::vector<short> vecsResFifo;
    CVector<short> vecsChunk;
    CVector<short> vecsPace;

    virtual void InitInternal(CParameter& TransmParam);
    virtual void ProcessDataInternal(CParameter& Parameter);
};


#endif // CTRANSMITDATA_H
