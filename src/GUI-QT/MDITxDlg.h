/******************************************************************************\
 * Dream, the simple window of the transmitter when it takes its multiplex from a
 * content server over MDI (--mdiin). See docs/MDI-INPUT-DESIGN.md.
 *
 * This program is free software; you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free Software
 * Foundation; either version 2 of the License, or (at your option) any later
 * version.
\******************************************************************************/

#ifndef MDITXDLG_H_INCLUDED
#define MDITXDLG_H_INCLUDED

#include <QDialog>
#include <QTimer>
#include <vector>
#include <string>

class QLineEdit;
class QPushButton;
class QLabel;
class QComboBox;
class CTx;

class MDITxDialog : public QDialog
{
    Q_OBJECT

public:
    MDITxDialog(CTx&, QWidget* parent = nullptr);
    virtual ~MDITxDialog();

protected:
    virtual void closeEvent(QCloseEvent*);

private slots:
    void OnStartStop();
    void OnTimer();
    void OnOutputDevice(int);

private:
    CTx& tx;
    QLineEdit* pAddress;
    QPushButton* pStartStop;
    QComboBox* pOutput;
    QLabel* pState;
    QLabel* pChannel;
    QLabel* pCounters;
    QTimer Timer;
    std::vector<std::string> outputNames;
    bool bStarted;
};

#endif
