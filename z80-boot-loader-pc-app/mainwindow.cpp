#include "mainwindow.h"
#include "ui_mainwindow.h"

#include <QMessageBox>
#include <QFileDialog>
#include <QDir>
#include <QFile>
#include <QKeyEvent>
#include <QScrollBar>
#include <QGuiApplication>
#include <QClipboard>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>

void MainWindow::comPortListRfsh() {
    QString t = ui->comboBox_Port->currentText();
    ui->comboBox_Port->clear();
    const auto infos = QSerialPortInfo::availablePorts();
    for (const QSerialPortInfo &info: infos ) {
        // Filter out virtual tty's
        if(!info.portName().contains("ttyS")) {
            ui->comboBox_Port->addItem(info.portName());
        }
    }
    ui->comboBox_Port->setCurrentText(t);
}

void MainWindow::sendLine() {
    if(serial->isOpen()) {
        serial->write(ui->lineEdit_TextLine->text().toLocal8Bit() + "\r");
    }
    ui->lineEdit_TextLine->clear();
}

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow) {
    ui->setupUi(this);

    ui->plainTextEdit->installEventFilter(this);

    comPortListRfsh();

    serialTimeoutTimer = new QTimer;
    serialTimeoutTimer->setInterval(10);
    updateRcvTextTimer = new QTimer;
    updateRcvTextTimer->setInterval(10);
    updateRcvTextTimer->start();
    sendDataTimer = new QTimer;
    sendDataTimer->setInterval(1);
    serial = new QSerialPort();
    sendState_e = SEND_STATE_IDLE;

    ui->pushButton_Clear->setEnabled(false);
    ui->pushButton_Upload->setEnabled(false);
    ui->pushButton_Send->setEnabled(false);
    ui->lineEdit_TextLine->setInputMethodHints(Qt::InputMethodHint::ImhUppercaseOnly);

    ui->comboBox_TransformSend->addItems(QStringList({"NONE", "UPPERCASE", "LOWERCASE"}));

    QString stringHistoryJson;
    QFile fileHistory;
    fileHistory.setFileName("history.json");
    if(fileHistory.open(QIODevice::ReadOnly | QIODevice::Text)) {
        stringHistoryJson = fileHistory.readAll();
        fileHistory.close();
        QJsonDocument d = QJsonDocument::fromJson(stringHistoryJson.toUtf8());
        QStringList slstOptions(d["history"].toVariant().toStringList());
        ui->comboBox_FilePath->addItems(slstOptions);
        ui->comboBox_FilePath->setCurrentIndex(d["selected"].toInt());
        ui->comboBox_TransformSend->setCurrentIndex(d["transform_mode"].toInt());
    }/* else {
        fileHistory.open(QIODevice::WriteOnly | QIODevice::Text);
        fileHistory.write("{\n\t\"history\": []\n}");
        fileHistory.close();
    }*/

    listUsbTimer.setInterval(1000);
    listUsbTimer.start();
    serial = new QSerialPort();
    connect(&listUsbTimer, &QTimer::timeout, this, [this]() {
        bool equal = true;
        QList<QSerialPortInfo> infos = QSerialPortInfo::availablePorts();
        for (int i = 0; i < infos.size(); i++) {
            if(i < portListLast.size()) {
                if(infos[i].portName().compare(portListLast[i].portName())) {
                    equal = false;
                    break;
                }
            } else {
                equal = false;
                break;
            }
        }
        if(!equal) {
            portListLast = infos;
            comPortListRfsh();
        }
    });

    connect(updateRcvTextTimer, &QTimer::timeout, this, [this]() {
        if(serialTimeoutTimer->isActive() && ui->pushButton_Send->isEnabled()) {
            QString tmpRcvTxt(receiveArray);
            tmpRcvTxt = tmpRcvTxt.replace("\n\r", "\r");
            tmpRcvTxt = tmpRcvTxt.replace("\r\n", "\r");
            int a = ui->plainTextEdit->toPlainText().lastIndexOf("|");
            if(a == 0) {
                ui->plainTextEdit->setPlainText(tmpRcvTxt + "|");
            } else {
                ui->plainTextEdit->setPlainText(ui->plainTextEdit->toPlainText().mid(0, a) + tmpRcvTxt + "|");
            }
            ui->plainTextEdit->verticalScrollBar()->setValue(ui->plainTextEdit->verticalScrollBar()->maximum());
            receiveArray.clear();
        }
    });

    connect(serialTimeoutTimer, &QTimer::timeout, this, [this]() {
        serialTimeoutTimer->stop();
        QString tmpRcvTxt(receiveArray);
        tmpRcvTxt = tmpRcvTxt.replace("\n\r", "\r");
        tmpRcvTxt = tmpRcvTxt.replace("\r\n", "\r");
        if(sendState_e == SEND_STATE_IDLE) {
            int a = ui->plainTextEdit->toPlainText().lastIndexOf("|");
            if(a == 0) {
                ui->plainTextEdit->setPlainText(tmpRcvTxt + "|");
            } else {
                ui->plainTextEdit->setPlainText(ui->plainTextEdit->toPlainText().mid(0, a) + tmpRcvTxt + "|");
            }
            ui->plainTextEdit->verticalScrollBar()->setValue(ui->plainTextEdit->verticalScrollBar()->maximum());
        } else if(tmpRcvTxt.contains("Waiting for upload") && sendState_e == SEND_STATE_RESET_WAIT) {
            sendState_e = SEND_STATE_SEND_DATA;
        }
        receiveArray.clear();
    });
    connect(sendDataTimer, &QTimer::timeout, this, [this]() {
        sendDataTimer->stop();
        if(sendState_e == SEND_STATE_RESET) {
            serial->write("r");
            sendState_e = SEND_STATE_RESET_WAIT;
        } else if(sendState_e == SEND_STATE_SEND_DATA){
            QByteArray tmp;
            int remLen = 16;
            if(dataToSend.length() - dataToSendPtr < remLen) {
                remLen = dataToSend.length() - dataToSendPtr;
            }
            if(remLen <= 0) {
                serial->write("\r");
                sendState_e = SEND_STATE_IDLE;
                ui->pushButton_Send->setEnabled(true);
                ui->pushButton_PasteFromClipboard->setEnabled(true);
                return;
            }
            tmp = dataToSend.mid(dataToSendPtr, remLen);
            QString arr(tmp.toHex());
            arr = arr.remove('\0');
            serial->write(arr.toLocal8Bit());
            dataToSendPtr += remLen;
            ui->progressBar->setValue(dataToSendPtr);
        }
        sendDataTimer->start();
    });
    connect(serial, &QSerialPort::readyRead, this, [this]() {
        receiveArray.append(serial->readAll());
        serialTimeoutTimer->stop();
        serialTimeoutTimer->start();
    });
    connect(ui->pushButton_Connect, &QPushButton::clicked, this, [this]() {
        if(!ui->pushButton_Connect->text().compare("Open")) {
            ui->pushButton_Connect->setText("Close");
            serial->setPortName(ui->comboBox_Port->currentText());
            serial->setBaudRate(QSerialPort::Baud115200);
            serial->setDataBits(QSerialPort::Data8);
            serial->setParity(QSerialPort::NoParity);
            serial->setStopBits(QSerialPort::OneStop);
            serial->setFlowControl(QSerialPort::HardwareControl);
            if(serial->isOpen() || !serial->open(QIODevice::ReadWrite)) {
                ui->pushButton_Connect->setText("Open");
                QMessageBox messageBox;
                messageBox.critical(0,"Error","Can't open " + serial->portName() + ", error code: " + serial->errorString());
                return;
            }
            ui->plainTextEdit->clear();
            ui->plainTextEdit->setPlainText("|");
            ui->comboBox_Port->setEnabled(false);
            ui->pushButton_Clear->setEnabled(true);
            ui->pushButton_Upload->setEnabled(true);
            ui->pushButton_Send->setEnabled(true);
            ui->pushButton_PasteFromClipboard->setEnabled(true);
        } else {
            ui->pushButton_Connect->setText("Open");
            serial->close();
            ui->comboBox_Port->setEnabled(true);
            ui->pushButton_Clear->setEnabled(false);
            ui->pushButton_Upload->setEnabled(false);
            ui->pushButton_Send->setEnabled(false);
            ui->pushButton_PasteFromClipboard->setEnabled(false);
        }
    });

    connect(ui->pushButton_OpenFile, &QPushButton::clicked, this, [this]() {
        QString filePath(QFileDialog::getOpenFileName(this, tr("Open Binary file"), "", tr("Binary Files (*.bin)")));
        if(filePath.length() != 0) {
            if(ui->comboBox_FilePath->findText(filePath) >= 0) {
                return;
            }
            ui->comboBox_FilePath->addItem(filePath);
            ui->comboBox_FilePath->setCurrentText(filePath);
        }
    });

    connect(ui->pushButton_Upload, &QPushButton::clicked, this, [this]() {
        if(sendState_e != SEND_STATE_IDLE) {
            return;
        }
        QFile f(ui->comboBox_FilePath->currentText());
        if(!f.open(QIODevice::ReadOnly)) {
            QMessageBox messageBox;
            messageBox.critical(0,"Error","Can't open file:\r" + f.errorString());
            return;
        }
        ui->progressBar->setMaximum(f.size());
        ui->progressBar->setValue(0);
        dataToSend = f.readAll();
        dataToSendPtr = 0;
        sendState_e = SEND_STATE_RESET;
        sendDataTimer->setInterval(1);
        sendDataTimer->start();
        ui->pushButton_Send->setEnabled(false);
        ui->pushButton_PasteFromClipboard->setEnabled(false);
        f.close();
    });
    connect(ui->pushButton_Clear, &QPushButton::clicked, this, [this]() {
        ui->plainTextEdit->clear();
    });

    connect(ui->pushButton_Send, &QPushButton::clicked, this, [this]() {
        sendLine();
    });

    connect(ui->lineEdit_TextLine, &QLineEdit::returnPressed, this, [this]() {
        sendLine();
    });

    connect(ui->pushButton_PasteFromClipboard, &QPushButton::clicked, this, [this]() {
        if(serial->isOpen()) {
            const QClipboard *clipboard = QGuiApplication::clipboard();
            QString plainText = clipboard->text(QClipboard::Clipboard);
            plainText = plainText.replace("\n", "\r");
            serial->write(plainText.toLocal8Bit() + "\r");
        }
    });

    connect(ui->lineEdit_TextLine ,SIGNAL(textEdited(QString)), this, SLOT(TOUpper(QString)));
}

MainWindow::~MainWindow() {
    if (serial->isOpen()) {
        serial->close();
    }
    QFile fileHistory;
    fileHistory.setFileName("history.json");
    fileHistory.remove();
    if(fileHistory.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QJsonArray array;
        for (int index = 0; index < ui->comboBox_FilePath->count(); index++) {
            array.append(ui->comboBox_FilePath->itemText(index));
        }
        QJsonObject o;
        o["history"] = array;
        o["selected"] = ui->comboBox_FilePath->currentIndex();
        o["transform_mode"] = ui->comboBox_TransformSend->currentIndex();
        QJsonDocument d(o);
        fileHistory.write(d.toJson(QJsonDocument::Indented));
        fileHistory.close();
    }
    delete ui;
}

void MainWindow::TOUpper(QString txt) {
    if(ui->comboBox_TransformSend->currentIndex() == 1) {
        ui->lineEdit_TextLine->setText(txt.toUpper());
    } else if(ui->comboBox_TransformSend->currentIndex() == 2) {
        ui->lineEdit_TextLine->setText(txt.toLower());
    }
}

bool MainWindow::eventFilter( QObject *o, QEvent *e ) {
    if ( o == ui->plainTextEdit && e->type() == QEvent::KeyPress ) {
        // special processing for key press
        QKeyEvent *k = (QKeyEvent *)e;
        if(serial->isOpen()) {
            serial->write(QString(k->text().toUtf8().at(0)).toUtf8());
        }
        return true;
    } else if (o == ui->comboBox_Port) {
        if(e->type() == QEvent::MouseButtonPress) {
            comPortListRfsh();
        }
    } else {
        // standard event processing
        return false;
    }
    return QMainWindow::eventFilter(o, e);
}
