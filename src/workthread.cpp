#include "workthread.h"
WorkThread::WorkThread(QObject *parent) : QObject(parent)
{
    m_thread = new QThread;
    this->moveToThread(m_thread);   // 将该对象放入新建的线程，以后执行的信号对应的槽函数
                                    // 就都在这个线程里
    // 开启线程
    m_thread->start();
}

void WorkThread::stopAndWait()
{
    // The GUI owns the worker. Finish any active encode or socket write
    // before its resources are released.
    m_thread->quit();
    m_thread->wait();
}

WorkThread::~WorkThread()
{
    stopAndWait();
    delete m_thread;
}
