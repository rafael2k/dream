#include <QEventLoop>
#include <QThread>
#include <ctime>
#include "ctx.h"
#include "../DrmTransmitter.h"

CTx::CTx(CDRMTransmitter& nTx, CTRx *parent): CTRx(parent), tx(nTx), eRunState(STOPPED), bWaitForStart(false), bQuit(false)
{

}

CTx::~CTx()
{

}

void
CTx::run()
{
    QEventLoop eventLoop;
    qDebug("Working thread started");
    do
    {
        if (bWaitForStart)
        {
            /* wait for the Start button (Restart()) or for the end of the program */
            while (eRunState == STOPPED && !bQuit)
            {
                eventLoop.processEvents();
                QThread::msleep(20);
            }
            if (bQuit)
                break;
        }
        else
            eRunState = RESTART;

        try
        {
            do
            {
                /* Initialization of the modules */
                tx.Init();
                /* Set run flag */
                eRunState = RUNNING;

                /* Start the transmitter run routine */
                time_t tLastStatus = time(nullptr);
                do
                {
                    tx.process();
                    eventLoop.processEvents();
                    if (tx.IsMDIInput() && time(nullptr) - tLastStatus >= 10)
                    {
                        /* the console has no window: say what is going on now and then */
                        tLastStatus = time(nullptr);
                        qInfo("MDI %s: %s", tx.MDIChannel().c_str(), tx.MDIStatus().c_str());
                    }
                } while (eRunState == RUNNING && !tx.CanSoftStopExit() && !bQuit);
            }
            while (eRunState == RESTART && !bQuit);

            /* Closing the sound interfaces */
            tx.Close();
        }
        catch (CGenErr GenErr)
        {
            qDebug("%s", GenErr.strError.c_str());
            tx.SetLastError(GenErr.strError);
        }
        catch (string strError)
        {
            qDebug("%s", strError.c_str());
            tx.SetLastError(strError);
        }
        eRunState = STOPPED;
    } while (bWaitForStart && !bQuit);
    qDebug("Transmitter working thread complete");
}

void CTx::LoadSettings()
{
    tx.LoadSettings();
    emit InputDeviceChanged(QString::fromStdString(tx.GetInputDevice()));
    emit OutputDeviceChanged(QString::fromStdString(tx.GetOutputDevice()));
}

void CTx::SaveSettings()
{
    tx.SaveSettings();
}

void CTx::SetInputDevice(QString s)
{
    SetInputDevice(s.toStdString());
}

void CTx::SetOutputDevice(QString s)
{
    SetOutputDevice(s.toStdString());
}

void CTx::SetInputDevice(string s)
{
    tx.SetInputDevice(s);
    emit InputDeviceChanged(QString::fromStdString(tx.GetInputDevice()));
}

void CTx::SetOutputDevice(string s)
{
    tx.SetOutputDevice(s);
}

std::string CTx::GetInputDevice()
{
    return tx.GetInputDevice();
}

std::string CTx::GetOutputDevice()
{
    return tx.GetOutputDevice();
}

void CTx::EnumerateInputs(vector<string>& names, vector<string>& descriptions, string& defaultInput)
{
    tx.EnumerateInputs(names, descriptions, defaultInput);
}

void CTx::EnumerateOutputs(vector<string>& names, vector<string>& descriptions, string& defaultOutput)
{
    tx.EnumerateOutputs(names, descriptions, defaultOutput);
}

void CTx::Restart()
{
    eRunState = RESTART;
}

void CTx::Stop()
{
    if (eRunState != STOPPED)
        eRunState = STOP_REQUESTED;
}

CSettings* CTx::GetSettings()
{
    return tx.GetSettings();
}

void CTx::SetSettings(CSettings* s)
{
    tx.SetSettings(s);
}

CParameter*	CTx::GetParameters()
{
    return tx.GetParameters();
}

int CTx::GetIQOutput()
{
    return tx.GetTransData()->GetIQOutput();
}

bool CTx::isHighQualityIQ()
{
    return tx.GetTransData()->GetHighQualityIQ();
}

bool CTx::isOutputAmplified()
{
    return tx.GetTransData()->GetAmplifiedOutput();
}

bool CTx::CanEncode(int n)
{
    return tx.GetAudSrcEnc()->CanEncode(CAudioParam::EAudCod(n));
}

_REAL CTx::GetCarrierOffset()
{
    return tx.GetCarOffset();
}

int CTx::GetLevelMeterLeft()
{
    return tx.GetReadData()->GetLevelMeterLeft();
}

int CTx::GetLevelMeterRight()
{
    return tx.GetReadData()->GetLevelMeterRight();
}

int CTx::GetLevelMeter()
{
    return tx.GetReadData()->GetLevelMeter();
}

bool CTx::GetTransmissionStatus(string s, _REAL r)
{
    return tx.GetAudSrcEnc()->GetTransStat(s, r);
}

int CTx::GetFrequency()
{
    return 0; // Tx does not do RF Upconversion
}

void CTx::SetFrequency(int)
{
}


void CTx::SetTextMessage(string s)
{
    tx.GetAudSrcEnc()->SetTextMessage(s);
}

void CTx::ClearTextMessage()
{
    tx.GetAudSrcEnc()->ClearTextMessage();
}

void CTx::SetPicFileName(string s, string f)
{
    tx.GetAudSrcEnc()->SetPicFileName(s, f);
}

void CTx::SetPathRemoval(bool b)
{
    tx.GetAudSrcEnc()->SetPathRemoval(b);
}

void CTx::ClearPicFileNames()
{
    tx.GetAudSrcEnc()->ClearPicFileNames();
}

void CTx::SetHighQualityIQ(bool b)
{
    tx.GetTransData()->SetHighQualityIQ(b);
}

void CTx::SetOutputAmplified(bool b)
{
    tx.GetTransData()->SetAmplifiedOutput(b);
}

void CTx::SetCarrierOffset(_REAL r)
{
    tx.GetTransData()->SetCarOffset(r);
}

void CTx::SetIQOutput(int n)
{
    tx.GetTransData()->SetIQOutput(CTransmitData::EOutFormat(n));
}

void CTx::SetMDIInput(const std::string& s)
{
    tx.SetMDIInput(s);
}

std::string CTx::GetMDIInput()
{
    return tx.GetMDIInput();
}

std::string CTx::MDIStatus()
{
    return tx.MDIStatus();
}

std::string CTx::MDIChannel()
{
    return tx.MDIChannel();
}

std::string CTx::GetLastError()
{
    return tx.GetLastError();
}
