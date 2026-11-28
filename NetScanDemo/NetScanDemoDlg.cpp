
// NetScanDemoDlg.cpp : implementation file
//
#include "stdafx.h"
#include <iostream>
#include <algorithm>
#include <limits>
#include <objidl.h>
#include <atlconv.h>
#include <nlohmann/json.hpp>
#include <vector>
#include <string>
#include "NetScanDemo.h"
#include "NetScanDemoDlg.h"
#include "afxdialogex.h"
#include "../inc/RYPrtCtler.h"

#pragma comment(lib, "Ws2_32.lib")
#pragma comment(lib, "Ole32.lib")

#ifdef _DEBUG
#define new DEBUG_NEW
#endif

#define WM_UPDATE_PASS_COUNT      (WM_APP + 2)
#define WM_APPEND_PROCESS_LOG     (WM_APP + 3)
#define WM_SOCKET_FLASH_CONTROL   (WM_APP + 4)
#define WM_SOCKET_PRESS_INK_CONTROL (WM_APP + 5)
#define WM_PRINT_JOB_FINISHED     (WM_APP + 6)
#define WM_SOCKET_ENCODER_CONTROL (WM_APP + 7)

static const UINT_PTR SOCKET_PRESS_INK_TIMER_ID = 0x1200;
static const UINT_PTR AUTO_PRESS_INK_TIMER_ID = 0x1201;
static const DWORD AUTO_PRESS_INK_INTERVAL_MS = 60 * 1000;
static const DWORD AUTO_PRESS_INK_DURATION_MS = 1000;

BEGIN_MESSAGE_MAP(CPngStaticCtrl, CStatic)
	ON_WM_PAINT()
END_MESSAGE_MAP()

CPngStaticCtrl::CPngStaticCtrl()
	: m_nLoadedResourceID(0)
{
}

BOOL CPngStaticCtrl::LoadPngResource(UINT nResourceID)
{
	if (m_nLoadedResourceID == nResourceID && !m_Image.IsNull())
		return TRUE;

	m_nLoadedResourceID = 0;
	if (!m_Image.IsNull())
		m_Image.Destroy();

	HINSTANCE hResourceInstance = AfxGetResourceHandle();
	HRSRC hResource = ::FindResource(
		hResourceInstance, MAKEINTRESOURCE(nResourceID), _T("PNG"));
	if (hResource == NULL)
		return FALSE;

	const DWORD nResourceSize = ::SizeofResource(hResourceInstance, hResource);
	HGLOBAL hLoadedResource = ::LoadResource(hResourceInstance, hResource);
	const void* pResourceData = hLoadedResource != NULL
		? ::LockResource(hLoadedResource)
		: NULL;
	if (pResourceData == NULL || nResourceSize == 0)
		return FALSE;

	HGLOBAL hResourceCopy = ::GlobalAlloc(GMEM_MOVEABLE, nResourceSize);
	if (hResourceCopy == NULL)
		return FALSE;

	void* pResourceCopy = ::GlobalLock(hResourceCopy);
	if (pResourceCopy == NULL)
	{
		::GlobalFree(hResourceCopy);
		return FALSE;
	}
	::CopyMemory(pResourceCopy, pResourceData, nResourceSize);
	::GlobalUnlock(hResourceCopy);

	IStream* pStream = NULL;
	HRESULT hResult = ::CreateStreamOnHGlobal(hResourceCopy, TRUE, &pStream);
	if (FAILED(hResult))
	{
		::GlobalFree(hResourceCopy);
		return FALSE;
	}

	hResult = m_Image.Load(pStream);
	pStream->Release();
	if (FAILED(hResult))
	{
		m_Image.Destroy();
		return FALSE;
	}

	m_nLoadedResourceID = nResourceID;
	Invalidate();
	return TRUE;
}

BOOL CPngStaticCtrl::HasImage() const
{
	return !m_Image.IsNull();
}

void CPngStaticCtrl::OnPaint()
{
	CPaintDC dc(this);
	CRect rcClient;
	GetClientRect(&rcClient);
	dc.FillSolidRect(&rcClient, ::GetSysColor(COLOR_BTNFACE));
	if (m_Image.IsNull() || rcClient.IsRectEmpty())
		return;

	const int nImageWidth = m_Image.GetWidth();
	const int nImageHeight = m_Image.GetHeight();
	if (nImageWidth <= 0 || nImageHeight <= 0)
		return;

	const double fScaleX = static_cast<double>(rcClient.Width()) / nImageWidth;
	const double fScaleY = static_cast<double>(rcClient.Height()) / nImageHeight;
	const double fScale = fScaleX < fScaleY ? fScaleX : fScaleY;
	const int nDrawWidth = static_cast<int>(nImageWidth * fScale + 0.5);
	const int nDrawHeight = static_cast<int>(nImageHeight * fScale + 0.5);
	const int nDrawX = (rcClient.Width() - nDrawWidth) / 2;
	const int nDrawY = (rcClient.Height() - nDrawHeight) / 2;
	m_Image.Draw(dc.GetSafeHdc(), nDrawX, nDrawY, nDrawWidth, nDrawHeight,
		0, 0, nImageWidth, nImageHeight);
}

extern RYUSR_PARAM g_sysParam;
PRTJOB_ITEM g_testJob;
PRTIMG_LAYER g_PrtImgLayer;
RYCalbrationParam g_Calbration;
BOOL g_bPHValid[MAX_PH_CNT] = { 0 };
// CAboutDlg dialog used for App About
LPPRINTER_INFO g_pSysInfo;
UINT g_nPHType = 0;
bool g_IsRoladWave = false;

static void WriteProcessLog(CNetScanDemoDlg* pDlg, LPCTSTR pszFormat, ...)
{
	if (pDlg == NULL || !::IsWindow(pDlg->GetSafeHwnd()))
		return;
	CString* pMessage = new CString;
	va_list args;
	va_start(args, pszFormat);
	pMessage->FormatV(pszFormat, args);
	va_end(args);
	if (!pDlg->PostMessage(WM_APPEND_PROCESS_LOG, 0, reinterpret_cast<LPARAM>(pMessage)))
		delete pMessage;
}

static const u_short SOCKET_SERVER_PORT = 19090;
static const u_short PYTHON_LISTENER_PORT = 19091;
static const DWORD PYTHON_CONNECTION_CHECK_MS = 3000;

// 仅连接本机Python监听端口，非阻塞连接限制耗时，避免阻塞事件广播。
static SOCKET ConnectPythonListener()
{
	SOCKET hSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (hSocket == INVALID_SOCKET)
		return INVALID_SOCKET;
	u_long nNonBlocking = 1;
	if (ioctlsocket(hSocket, FIONBIO, &nNonBlocking) == SOCKET_ERROR)
	{
		closesocket(hSocket);
		return INVALID_SOCKET;
	}
	sockaddr_in address = {};
	address.sin_family = AF_INET;
	address.sin_port = htons(PYTHON_LISTENER_PORT);
	address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	int nResult = connect(hSocket, reinterpret_cast<sockaddr*>(&address), sizeof(address));
	if (nResult == SOCKET_ERROR)
	{
		const int nError = WSAGetLastError();
		if (nError != WSAEWOULDBLOCK && nError != WSAEINPROGRESS)
		{
			closesocket(hSocket);
			return INVALID_SOCKET;
		}
		fd_set writeSet, errorSet;
		FD_ZERO(&writeSet);
		FD_ZERO(&errorSet);
		FD_SET(hSocket, &writeSet);
		FD_SET(hSocket, &errorSet);
		timeval timeout = {};
		timeout.tv_usec = 200000;
		nResult = select(0, NULL, &writeSet, &errorSet, &timeout);
		int nSocketError = 0;
		int nErrorLength = sizeof(nSocketError);
		if (nResult <= 0 || !FD_ISSET(hSocket, &writeSet) ||
			getsockopt(hSocket, SOL_SOCKET, SO_ERROR,
				reinterpret_cast<char*>(&nSocketError), &nErrorLength) == SOCKET_ERROR ||
			nSocketError != 0)
		{
			closesocket(hSocket);
			return INVALID_SOCKET;
		}
	}
	nNonBlocking = 0;
	if (ioctlsocket(hSocket, FIONBIO, &nNonBlocking) == SOCKET_ERROR)
	{
		closesocket(hSocket);
		return INVALID_SOCKET;
	}
	return hSocket;
}

static void SetSocketSendTimeout(SOCKET hSocket)
{
	const DWORD dwTimeout = 1000;
	setsockopt(hSocket, SOL_SOCKET, SO_SNDTIMEO,
		reinterpret_cast<const char*>(&dwTimeout), sizeof(dwTimeout));
}

static BOOL SendPythonProbe(SOCKET hSocket, LONG nRequest)
{
	char szProbe[64] = {};
	sprintf_s(szProbe, "PING TOKEN=%ld\r\n", nRequest);
	const int nLength = static_cast<int>(strlen(szProbe));
	return send(hSocket, szProbe, nLength, 0) == nLength;
}

static std::string FormatSocketReceivedData(const char* pData, int nLength);

struct SocketFlashResult
{
	BOOL bBeforeState;
	BOOL bAfterState;
	int nError;
};

struct SocketPressInkRequest
{
	double fSeconds;
	HANDLE hCompletedEvent;
	int nError;
};

enum SocketEncoderAction
{
	ENCODER_RESET_BEGIN,
	ENCODER_RESET_EXECUTE,
	ENCODER_RESET_END,
	ENCODER_RESET_CANCEL
};

struct SocketEncoderRequest
{
	SocketEncoderAction action;
	SOCKET hOwner;
	LONG nToken;
	const char* pszError;
};

static const char* const ENCODER_COMMAND_NAMES[] = {
	"ENCODER_RESET_BEGIN", "RESET_ENCODER", "ENCODER_RESET_END", "ENCODER_RESET_CANCEL"
};

static int GetSocketEncoderAction(const std::string& command)
{
	for (int i = 0; i < _countof(ENCODER_COMMAND_NAMES); ++i)
	{
		const size_t nLength = strlen(ENCODER_COMMAND_NAMES[i]);
		if (_strnicmp(command.c_str(), ENCODER_COMMAND_NAMES[i], nLength) == 0 &&
			(command.size() == nLength || command[nLength] == ' ' || command[nLength] == '\t'))
			return i;
	}
	return -1;
}

static void CancelSocketEncoderReservation(CNetScanDemoDlg* pDlg, SOCKET hOwner)
{
	if (::IsWindow(pDlg->GetSafeHwnd()))
	{
		SocketEncoderRequest request = {};
		request.action = ENCODER_RESET_CANCEL;
		request.hOwner = hOwner;
		// TOKEN=0仅供本地断线清理；网络命令必须使用正整数TOKEN。
		pDlg->SendMessage(WM_SOCKET_ENCODER_CONTROL, 0, reinterpret_cast<LPARAM>(&request));
	}
}

BOOL CNetScanDemoDlg::StartSocketServer()
{
	if (m_pSocketServerThread != NULL)
		return TRUE;

	WSADATA wsaData = {};
	const int nWsaResult = WSAStartup(MAKEWORD(2, 2), &wsaData);
	if (nWsaResult != 0)
	{
		WriteProcessLog(this, _T("Socket Server初始化失败：WSAStartup=%d"), nWsaResult);
		return FALSE;
	}
	m_bSocketInitialized = TRUE;
	InterlockedExchange(&m_lStopSocketServer, 0);
	m_SocketStopEvent.ResetEvent();
	{
		CSingleLock lock(&m_SocketEventLock, TRUE);
		m_SocketEventQueue.clear();
	}

	CWinThread* pThread = AfxBeginThread(SocketServerThread, this,
		THREAD_PRIORITY_NORMAL, 0, CREATE_SUSPENDED);
	if (pThread == NULL)
	{
		InterlockedExchange(&m_lStopSocketServer, 1);
		WSACleanup();
		m_bSocketInitialized = FALSE;
		WriteProcessLog(this, _T("Socket Server线程创建失败"));
		return FALSE;
	}
	pThread->m_bAutoDelete = FALSE;
	m_pSocketServerThread = pThread;
	pThread->ResumeThread();
	return TRUE;
}

BOOL CNetScanDemoDlg::EnsurePythonCommunication()
{
	if (m_bCheckingPythonConnection || m_bClosing)
		return FALSE;
	if (m_nEncoderResetToken != 0)
	{
		AfxMessageBox(_T("Python正在执行重置编码流程，请等待完成或在Python端停止后再启动任务。"));
		return FALSE;
	}
	if (m_pSocketPressInkRequest != NULL || m_bAutoPressInkActive)
	{
		AfxMessageBox(_T("当前正在压墨，请等待压墨完成后再启动打印任务。"));
		return FALSE;
	}
	if (!m_bSocketInitialized || m_pSocketServerThread == NULL ||
		InterlockedCompareExchange(&m_lStopSocketServer, 0, 0) != 0)
	{
		AfxMessageBox(_T("通信服务未启动，不能启动打印任务。请检查Socket启动日志。"));
		return FALSE;
	}

	m_bCheckingPythonConnection = TRUE;
	// 探测期间冻结整个窗口，防止已校验的目录和图层参数被UI重入修改。
	EnableWindow(FALSE);
	const LONG nRequest = InterlockedIncrement(&m_lPythonProbeRequest);
	const DWORD dwStartTick = GetTickCount();
	WriteProcessLog(this, _T("启动前检查Python通信：请求=%ld，超时=%lu ms"),
		nRequest, PYTHON_CONNECTION_CHECK_MS);
	BOOL bConfirmed = FALSE;
	BOOL bQuitting = FALSE;
	while (::IsWindow(GetSafeHwnd()) && !m_bClosing && !bQuitting &&
		InterlockedCompareExchange(&m_lStopSocketServer, 0, 0) == 0 &&
		GetTickCount() - dwStartTick < PYTHON_CONNECTION_CHECK_MS)
	{
		if (InterlockedCompareExchange(&m_lPythonProbeReply, 0, 0) == nRequest)
		{
			bConfirmed = TRUE;
			break;
		}
		// 继续处理UI消息，尤其Socket维护命令的SendMessage，避免互相等待。
		if (MsgWaitForMultipleObjects(0, NULL, FALSE, 50, QS_ALLINPUT) == WAIT_OBJECT_0)
		{
			MSG message = {};
			for (int i = 0; i < 32 && ::PeekMessage(&message, NULL, 0, 0, PM_REMOVE); ++i)
			{
				if (message.message == WM_QUIT)
				{
					::PostQuitMessage(static_cast<int>(message.wParam));
					bQuitting = TRUE;
					break;
				}
				if (!AfxGetApp()->PreTranslateMessage(&message))
				{
					::TranslateMessage(&message);
					::DispatchMessage(&message);
				}
			}
		}
	}
	m_bCheckingPythonConnection = FALSE;
	if (!::IsWindow(GetSafeHwnd()) || m_bClosing || bQuitting ||
		InterlockedCompareExchange(&m_lStopSocketServer, 0, 0) != 0)
		return FALSE;
	EnableWindow(TRUE);
	// 断开会撤销确认；结束检查时再次核对，不能消费已知失效的快照。
	bConfirmed = bConfirmed &&
		InterlockedCompareExchange(&m_lPythonProbeReply, 0, 0) == nRequest;
	if (m_nEncoderResetToken != 0)
	{
		WriteProcessLog(this, _T("编码器复位预约尚未释放，打印任务未启动"));
		return FALSE;
	}
	if (m_pSocketPressInkRequest != NULL || m_bAutoPressInkActive)
	{
		WriteProcessLog(this, _T("通信检查期间开始压墨，打印任务未启动"));
		AfxMessageBox(_T("当前正在压墨，请等待压墨完成后再启动打印任务。"));
		return FALSE;
	}
	if (!bConfirmed)
	{
		WriteProcessLog(this, _T("Python通信确认失败，打印任务未启动"));
		AfxMessageBox(_T("未收到Python程序的通信确认，打印任务未启动。\r\n"
			"请运行更新后的PLC Python程序。\r\n"
			"支持Python连接本机19090，或MFC主动连接Python的127.0.0.1:19091。"));
		return FALSE;
	}
	WriteProcessLog(this, _T("Python通信已确认，请求=%ld，允许启动打印任务"), nRequest);
	return TRUE;
}

void CNetScanDemoDlg::QueueSocketEvent(const std::string& eventText)
{
	CSingleLock lock(&m_SocketEventLock, TRUE);
	m_SocketEventQueue.push_back(eventText);
}

void CNetScanDemoDlg::NotifySocketStartEvent(int nTotalLayers)
{
	char szEvent[64] = {};
	sprintf_s(szEvent, "EVENT START_JOB TOTAL_LAYERS=%d\r\n", nTotalLayers);
	QueueSocketEvent(szEvent);
}

void CNetScanDemoDlg::NotifySocketLayerStartEvent(int nLayerNumber)
{
	char szEvent[64] = {};
	sprintf_s(szEvent, "EVENT LAYER_START LAYER=%d\r\n", nLayerNumber);
	QueueSocketEvent(szEvent);
}

void CNetScanDemoDlg::NotifySocketPassReadyEvent(int nCurrentPass, int nTotalPass,
	int nStepVector, float fYStartPosition, BOOL bIsNullPass)
{
	char szEvent[128] = {};
	if (nCurrentPass == 1)
	{
		const double fYStartPositionUm = static_cast<double>(fYStartPosition) * 1000.0;
		sprintf_s(szEvent,
			"EVENT PASS_READY CURRENT=%d TOTAL=%d STEP=%.3f EMPTY=%d\r\n",
			nCurrentPass, nTotalPass, fYStartPositionUm, bIsNullPass ? 1 : 0);
	}
	else
	{
		sprintf_s(szEvent,
			"EVENT PASS_READY CURRENT=%d TOTAL=%d STEP=%d EMPTY=%d\r\n",
			nCurrentPass, nTotalPass, nStepVector, bIsNullPass ? 1 : 0);
	}
	QueueSocketEvent(szEvent);
}

void CNetScanDemoDlg::NotifySocketPrintJobCompletedEvent(int nTotalLayers)
{
	char szEvent[80] = {};
	sprintf_s(szEvent,
		"EVENT PRINT_JOB_COMPLETED TOTAL_LAYERS=%d\r\n", nTotalLayers);
	QueueSocketEvent(szEvent);
}

void CNetScanDemoDlg::StopSocketServer()
{
	InterlockedExchange(&m_lStopSocketServer, 1);
	m_SocketStopEvent.SetEvent();
	if (m_pSocketServerThread != NULL)
	{
		HANDLE hThread = m_pSocketServerThread->m_hThread;
		while (WaitForSingleObject(hThread, 0) != WAIT_OBJECT_0)
		{
			// 仅派发跨线程SendMessage，不重入用户操作；停止后的维护请求会被拒绝。
			const DWORD dwResult = MsgWaitForMultipleObjects(1, &hThread, FALSE,
				50, QS_SENDMESSAGE);
			if (dwResult == WAIT_OBJECT_0 + 1)
			{
				MSG message = {};
				::PeekMessage(&message, NULL, 0, 0, PM_NOREMOVE);
			}
		}
		delete m_pSocketServerThread;
		m_pSocketServerThread = NULL;
	}
	if (m_bSocketInitialized)
	{
		WSACleanup();
		m_bSocketInitialized = FALSE;
	}
}

UINT CNetScanDemoDlg::SocketServerThread(LPVOID lpvoid)
{
	CNetScanDemoDlg* pDlg = static_cast<CNetScanDemoDlg*>(lpvoid);
	if (pDlg == NULL)
		return 1;

	SOCKET hListenSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (hListenSocket == INVALID_SOCKET)
	{
		WriteProcessLog(pDlg, _T("Socket Server创建监听Socket失败：%d"), WSAGetLastError());
		return 1;
	}
	pDlg->m_hListenSocket = hListenSocket;

	sockaddr_in serverAddr = {};
	serverAddr.sin_family = AF_INET;
	serverAddr.sin_port = htons(SOCKET_SERVER_PORT);
	serverAddr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	if (bind(hListenSocket, reinterpret_cast<sockaddr*>(&serverAddr), sizeof(serverAddr)) == SOCKET_ERROR)
	{
		WriteProcessLog(pDlg, _T("Socket Server绑定127.0.0.1:%u失败：%d"),
			SOCKET_SERVER_PORT, WSAGetLastError());
		closesocket(hListenSocket);
		pDlg->m_hListenSocket = INVALID_SOCKET;
		return 1;
	}
	if (listen(hListenSocket, SOMAXCONN) == SOCKET_ERROR)
	{
		WriteProcessLog(pDlg, _T("Socket Server监听失败：%d"), WSAGetLastError());
		closesocket(hListenSocket);
		pDlg->m_hListenSocket = INVALID_SOCKET;
		return 1;
	}

	WriteProcessLog(pDlg, _T("Socket Server已启动：127.0.0.1:%u"), SOCKET_SERVER_PORT);
	std::vector<SOCKET> clientSockets;
	std::vector<std::string> receiveBuffers;
	std::vector<BOOL> pythonPeers;
	SOCKET hReverseSocket = INVALID_SOCKET;
	DWORD dwReverseStartTick = 0;
	DWORD dwLastConnectTick = GetTickCount() - 1000;
	LONG nLastProbeRequest = 0;
	const auto removeClient = [&](size_t i)
	{
		CancelSocketEncoderReservation(pDlg, clientSockets[i]);
		if (pythonPeers[i])
			InterlockedExchange(&pDlg->m_lPythonProbeReply, 0);
		if (clientSockets[i] == hReverseSocket)
			hReverseSocket = INVALID_SOCKET;
		shutdown(clientSockets[i], SD_BOTH);
		closesocket(clientSockets[i]);
		clientSockets.erase(clientSockets.begin() + i);
		receiveBuffers.erase(receiveBuffers.begin() + i);
		pythonPeers.erase(pythonPeers.begin() + i);
	};
	const auto addClient = [&](SOCKET hSocket) -> BOOL
	{
		SetSocketSendTimeout(hSocket);
		clientSockets.push_back(hSocket);
		receiveBuffers.push_back(std::string());
		pythonPeers.push_back(FALSE);
		const char szReady[] = "NETSCAN_SERVER_READY\r\n";
		if (send(hSocket, szReady, sizeof(szReady) - 1, 0) != sizeof(szReady) - 1)
		{
			removeClient(clientSockets.size() - 1);
			return FALSE;
		}
		return TRUE;
	};
	while (InterlockedCompareExchange(&pDlg->m_lStopSocketServer, 0, 0) == 0)
	{
		// 双方均可主动连接，但反向尝试只在没有已识别Python通道时进行。
		const DWORD dwNow = GetTickCount();
		for (size_t i = 0; i < clientSockets.size(); ++i)
		{
			if (clientSockets[i] == hReverseSocket && !pythonPeers[i] &&
				dwNow - dwReverseStartTick >= 2000)
			{
				removeClient(i);
				break;
			}
		}
		if (hReverseSocket == INVALID_SOCKET &&
			std::find(pythonPeers.begin(), pythonPeers.end(), TRUE) == pythonPeers.end() &&
			dwNow - dwLastConnectTick >= 1000 && clientSockets.size() < FD_SETSIZE - 1)
		{
			dwLastConnectTick = dwNow;
			hReverseSocket = ConnectPythonListener();
			if (hReverseSocket != INVALID_SOCKET)
			{
				dwReverseStartTick = GetTickCount();
				if (addClient(hReverseSocket))
					WriteProcessLog(pDlg, _T("MFC已主动连接Python：127.0.0.1:%u，等待HELLO确认"),
						PYTHON_LISTENER_PORT);
			}
		}

		const LONG nProbeRequest = InterlockedCompareExchange(&pDlg->m_lPythonProbeRequest, 0, 0);
		if (nProbeRequest > 0 && nProbeRequest != nLastProbeRequest)
		{
			nLastProbeRequest = nProbeRequest;
			for (size_t i = 0; i < clientSockets.size();)
			{
				if (pythonPeers[i] && !SendPythonProbe(clientSockets[i], nProbeRequest))
				{
					removeClient(i);
					continue;
				}
				++i;
			}
		}
		std::vector<std::string> pendingEvents;
		{
			CSingleLock lock(&pDlg->m_SocketEventLock, TRUE);
			pendingEvents.swap(pDlg->m_SocketEventQueue);
		}
		for (size_t nEventIndex = 0; nEventIndex < pendingEvents.size() &&
			InterlockedCompareExchange(&pDlg->m_lStopSocketServer, 0, 0) == 0; ++nEventIndex)
		{
			const std::string& eventText = pendingEvents[nEventIndex];
			for (size_t i = 0; i < clientSockets.size() &&
				InterlockedCompareExchange(&pDlg->m_lStopSocketServer, 0, 0) == 0;)
			{
				const int nSent = send(clientSockets[i], eventText.data(),
					static_cast<int>(eventText.size()), 0);
				if (nSent != static_cast<int>(eventText.size()))
				{
					removeClient(i);
					continue;
				}
				++i;
			}
			const std::string eventLog = FormatSocketReceivedData(
				eventText.data(), static_cast<int>(eventText.size()));
			const CString szEventLog(eventLog.c_str());
			WriteProcessLog(pDlg, _T("Socket已广播事件：%s，客户端数=%u"),
				static_cast<LPCTSTR>(szEventLog),
				static_cast<unsigned int>(clientSockets.size()));
		}

		fd_set readSet;
		FD_ZERO(&readSet);
		FD_SET(hListenSocket, &readSet);
		for (size_t i = 0; i < clientSockets.size(); ++i)
			FD_SET(clientSockets[i], &readSet);

		timeval timeout = {};
		timeout.tv_usec = 200000;
		const int nSelectResult = select(0, &readSet, NULL, NULL, &timeout);
		if (nSelectResult == SOCKET_ERROR)
		{
			if (InterlockedCompareExchange(&pDlg->m_lStopSocketServer, 0, 0) == 0)
				WriteProcessLog(pDlg, _T("Socket Server select失败：%d"), WSAGetLastError());
			break;
		}
		if (nSelectResult == 0)
			continue;

		if (FD_ISSET(hListenSocket, &readSet))
		{
			sockaddr_in clientAddr = {};
			int nAddrLength = sizeof(clientAddr);
			SOCKET hClientSocket = accept(hListenSocket,
				reinterpret_cast<sockaddr*>(&clientAddr), &nAddrLength);
			if (hClientSocket != INVALID_SOCKET)
			{
				if (clientSockets.size() >= FD_SETSIZE - 1)
				{
					WriteProcessLog(pDlg, _T("Socket客户端连接被拒绝：已达到最大连接数"));
					closesocket(hClientSocket);
				}
				else
				{
					if (addClient(hClientSocket))
						WriteProcessLog(pDlg, _T("Socket客户端已连接：127.0.0.1:%u，当前连接数=%u"),
							ntohs(clientAddr.sin_port), static_cast<unsigned int>(clientSockets.size()));
				}
			}
		}

		for (size_t i = 0; i < clientSockets.size();)
		{
			SOCKET hClientSocket = clientSockets[i];
			if (!FD_ISSET(hClientSocket, &readSet))
			{
				++i;
				continue;
			}
			char szBuffer[1024];
			const int nReceived = recv(hClientSocket, szBuffer, sizeof(szBuffer), 0);
			if (nReceived <= 0)
			{
				removeClient(i);
				WriteProcessLog(pDlg, _T("Socket客户端已断开，当前连接数=%u"),
					static_cast<unsigned int>(clientSockets.size()));
				continue;
			}
			const std::string receivedLog = FormatSocketReceivedData(szBuffer, nReceived);
			const CString szReceivedLog(receivedLog.c_str());
			WriteProcessLog(pDlg, _T("Socket收到数据：%d字节，内容：%s"),
				nReceived, static_cast<LPCTSTR>(szReceivedLog));
			receiveBuffers[i].append(szBuffer, nReceived);
			if (receiveBuffers[i].size() > 4096)
			{
				const char szReply[] = "ERR COMMAND_TOO_LONG\r\n";
				send(hClientSocket, szReply, sizeof(szReply) - 1, 0);
				receiveBuffers[i].clear();
				WriteProcessLog(pDlg, _T("Socket命令过长，已丢弃"));
			}
			else
			{
				size_t nLineEnd = std::string::npos;
				while (InterlockedCompareExchange(&pDlg->m_lStopSocketServer, 0, 0) == 0 &&
					(nLineEnd = receiveBuffers[i].find('\n')) != std::string::npos)
				{
					std::string command = receiveBuffers[i].substr(0, nLineEnd);
					receiveBuffers[i].erase(0, nLineEnd + 1);
					while (!command.empty() &&
						(command[command.size() - 1] == '\r' || command[command.size() - 1] == ' ' ||
						 command[command.size() - 1] == '\t'))
					{
						command.erase(command.size() - 1);
					}
					const int nEncoderAction = GetSocketEncoderAction(command);
					if (_stricmp(command.c_str(), "HELLO PLC") == 0)
					{
						const char szReply[] = "OK HELLO PLC\r\n";
						if (send(hClientSocket, szReply, sizeof(szReply) - 1, 0) == sizeof(szReply) - 1)
						{
							pythonPeers[i] = TRUE;
							WriteProcessLog(pDlg, _T("Python通信通道已识别（%s）"),
								hClientSocket == hReverseSocket ? _T("MFC主动连接") : _T("Python主动连接"));
							const LONG nRequest = InterlockedCompareExchange(&pDlg->m_lPythonProbeRequest, 0, 0);
							if (nRequest > 0 && !SendPythonProbe(hClientSocket, nRequest))
								shutdown(hClientSocket, SD_BOTH);
						}
						else
							shutdown(hClientSocket, SD_BOTH);
					}
					else if (_strnicmp(command.c_str(), "PONG TOKEN=", 11) == 0)
					{
						LONG nToken = 0;
						char chExtra = 0;
						if (pythonPeers[i] && sscanf_s(command.c_str(), "PONG TOKEN=%ld %c",
							&nToken, &chExtra, 1) == 1 && nToken > 0 &&
							nToken == InterlockedCompareExchange(&pDlg->m_lPythonProbeRequest, 0, 0))
						{
							InterlockedExchange(&pDlg->m_lPythonProbeReply, nToken);
							WriteProcessLog(pDlg, _T("收到Python通信确认：TOKEN=%ld"), nToken);
						}
					}
					else if (_stricmp(command.c_str(), "GET_ENCODER") == 0)
					{
						if (!pythonPeers[i])
						{
							const char szReply[] = "ERR GET_ENCODER REASON=NOT_READY\r\n";
							send(hClientSocket, szReply, sizeof(szReply) - 1, 0);
						}
						else
						{
							const unsigned int nEncoder = DEV_GetPrinterEncValue();
							char szReply[128] = {};
							sprintf_s(szReply, "ENCODER POS=0x%08X DEC=%u\r\n",
								nEncoder, nEncoder);
							const int nReplyLength = static_cast<int>(strlen(szReply));
							if (send(hClientSocket, szReply, nReplyLength, 0) != nReplyLength)
								shutdown(hClientSocket, SD_BOTH);
						}
					}
					else if (nEncoderAction >= 0)
					{
						SocketEncoderRequest request = {};
						request.action = static_cast<SocketEncoderAction>(nEncoderAction);
						request.hOwner = hClientSocket;
						char chExtra = 0;
						if (sscanf_s(command.c_str(), "%*s TOKEN=%ld %c", &request.nToken,
							&chExtra, 1) != 1 || request.nToken <= 0)
							request.pszError = "INVALID_TOKEN";
						else if (!pythonPeers[i])
							request.pszError = "NOT_READY";
						else if (!::IsWindow(pDlg->GetSafeHwnd()))
							request.pszError = "STOPPING";
						else
							pDlg->SendMessage(WM_SOCKET_ENCODER_CONTROL, 0,
								reinterpret_cast<LPARAM>(&request));
						char szReply[160] = {};
						if (request.pszError != NULL)
							sprintf_s(szReply, "ERR %s TOKEN=%ld REASON=%s\r\n",
								ENCODER_COMMAND_NAMES[nEncoderAction], request.nToken, request.pszError);
						else if (request.action == ENCODER_RESET_EXECUTE)
							sprintf_s(szReply, "OK RESET_ENCODER TOKEN=%ld ENC=%u\r\n",
								request.nToken, static_cast<unsigned int>(ZERO_POSITION));
						else
							sprintf_s(szReply, "OK %s TOKEN=%ld\r\n",
								ENCODER_COMMAND_NAMES[nEncoderAction], request.nToken);
						const int nReplyLength = static_cast<int>(strlen(szReply));
						if (send(hClientSocket, szReply, nReplyLength, 0) != nReplyLength)
							shutdown(hClientSocket, SD_BOTH);
					}
					else if (_stricmp(command.c_str(), "FLASH") == 0)
					{
						if (!::IsWindow(pDlg->GetSafeHwnd()))
						{
							const char szReply[] = "ERR SERVER_STOPPING\r\n";
							send(hClientSocket, szReply, sizeof(szReply) - 1, 0);
						}
						else
						{
							SocketFlashResult flashResult = {};
							pDlg->SendMessage(WM_SOCKET_FLASH_CONTROL, 0,
								reinterpret_cast<LPARAM>(&flashResult));
							char szReply[128] = {};
							if (flashResult.nError == 0)
							{
								sprintf_s(szReply, "OK FLASH BEFORE=%s AFTER=%s\r\n",
									flashResult.bBeforeState ? "ON" : "OFF",
									flashResult.bAfterState ? "ON" : "OFF");
							}
							else if (flashResult.nError == 1)
							{
								sprintf_s(szReply,
									"ERR FLASH GET_STATE_FAILED BEFORE=UNKNOWN AFTER=UNKNOWN\r\n");
							}
							else if (flashResult.nError == 3)
							{
								sprintf_s(szReply, "ERR FLASH BUSY BEFORE=UNKNOWN AFTER=UNKNOWN\r\n");
							}
							else
							{
								sprintf_s(szReply, "ERR FLASH CONTROL_FAILED BEFORE=%s AFTER=%s\r\n",
									flashResult.bBeforeState ? "ON" : "OFF",
									flashResult.bAfterState ? "ON" : "OFF");
							}
							send(hClientSocket, szReply, static_cast<int>(strlen(szReply)), 0);
						}
					}
					else if (_strnicmp(command.c_str(), "PRESS_INK", 9) == 0 &&
						(command.size() == 9 || command[9] == ' ' || command[9] == '\t'))
					{
						double fSeconds = 0.0;
						char chExtra = 0;
						const int nFields = sscanf_s(command.c_str(), "PRESS_INK %lf %c",
							&fSeconds, &chExtra, 1);
						if (nFields != 1 || !(fSeconds > 0.0) || fSeconds > 3600.0)
						{
							const char szReply[] = "ERR PRESS_INK INVALID_TIME RANGE=(0,3600]\r\n";
							send(hClientSocket, szReply, sizeof(szReply) - 1, 0);
							WriteProcessLog(pDlg, _T("Socket压墨命令参数无效：%S"), command.c_str());
						}
						else if (!::IsWindow(pDlg->GetSafeHwnd()))
						{
							const char szReply[] = "ERR SERVER_STOPPING\r\n";
							send(hClientSocket, szReply, sizeof(szReply) - 1, 0);
						}
						else
						{
							SocketPressInkRequest request = {};
							request.fSeconds = fSeconds;
							request.nError = 0;
							request.hCompletedEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
							if (request.hCompletedEvent == NULL)
							{
								const char szReply[] = "ERR PRESS_INK INTERNAL_ERROR\r\n";
								send(hClientSocket, szReply, sizeof(szReply) - 1, 0);
							}
							else
							{
								WriteProcessLog(pDlg, _T("Socket收到压墨命令：%.3f秒"), fSeconds);
								pDlg->SendMessage(WM_SOCKET_PRESS_INK_CONTROL, 0,
									reinterpret_cast<LPARAM>(&request));
								if (request.nError == 0)
								{
									const DWORD dwWaitMilliseconds =
										static_cast<DWORD>(fSeconds * 1000.0) + 5000;
									HANDLE waitHandles[] = { request.hCompletedEvent,
										pDlg->m_SocketStopEvent.m_hObject };
									if (WaitForMultipleObjects(2, waitHandles, FALSE,
										dwWaitMilliseconds) != WAIT_OBJECT_0)
									{
										request.nError = 5;
										if (::IsWindow(pDlg->GetSafeHwnd()))
											pDlg->SendMessage(WM_SOCKET_PRESS_INK_CONTROL, 1,
												reinterpret_cast<LPARAM>(&request));
									}
								}

								char szReply[160] = {};
								if (request.nError == 0)
									sprintf_s(szReply,
										"OK PRESS_INK SECONDS=%.3f RESULT=COMPLETED STATE=OFF\r\n",
										fSeconds);
								else if (request.nError == 2)
									sprintf_s(szReply, "ERR PRESS_INK BUSY\r\n");
								else if (request.nError == 3)
									sprintf_s(szReply, "ERR PRESS_INK START_FAILED STATE=OFF\r\n");
								else if (request.nError == 4)
									sprintf_s(szReply, "ERR PRESS_INK STOP_FAILED STATE=UNKNOWN\r\n");
								else
									sprintf_s(szReply, "ERR PRESS_INK TIMEOUT STATE=OFF\r\n");
								send(hClientSocket, szReply, static_cast<int>(strlen(szReply)), 0);
								CloseHandle(request.hCompletedEvent);
							}
						}
					}
					else if (!command.empty())
					{
						const char szReply[] = "ERR UNKNOWN_COMMAND\r\n";
						send(hClientSocket, szReply, sizeof(szReply) - 1, 0);
						WriteProcessLog(pDlg, _T("Socket收到未知命令"));
					}
				}
			}
			++i;
		}
	}

	for (size_t i = 0; i < clientSockets.size(); ++i)
	{
		CancelSocketEncoderReservation(pDlg, clientSockets[i]);
		shutdown(clientSockets[i], SD_BOTH);
		closesocket(clientSockets[i]);
	}
	clientSockets.clear();
	receiveBuffers.clear();
	pythonPeers.clear();
	InterlockedExchange(&pDlg->m_lPythonProbeReply, 0);
	if (pDlg->m_hListenSocket == hListenSocket)
	{
		closesocket(hListenSocket);
		pDlg->m_hListenSocket = INVALID_SOCKET;
	}
	WriteProcessLog(pDlg, _T("Socket Server已停止"));
	return 0;
}
class CAboutDlg : public CDialogEx
{
public:
	CAboutDlg();

// Dialog Data
	enum { IDD = IDD_ABOUTBOX };

	protected:
	virtual void DoDataExchange(CDataExchange* pDX);    // DDX/DDV support

// Implementation
protected:
	DECLARE_MESSAGE_MAP()
};

CAboutDlg::CAboutDlg() : CDialogEx(CAboutDlg::IDD)
{
}

void CAboutDlg::DoDataExchange(CDataExchange* pDX)
{
	CDialogEx::DoDataExchange(pDX);
}

BEGIN_MESSAGE_MAP(CAboutDlg, CDialogEx)
END_MESSAGE_MAP()


// CNetScanDemoDlg dialog

void InitImgLayerInfo()
{
	//////////////////////层信息
	ZeroMemory(&g_PrtImgLayer, sizeof(PRTIMG_LAYER));
	g_PrtImgLayer.nLayerIndex = -1;	//保持递增关系
	g_PrtImgLayer.nXDPI = 720;
	g_PrtImgLayer.nYDPI = 600;
	g_PrtImgLayer.nColorCnts = 1;
	g_PrtImgLayer.nGrayBits=1;
	g_PrtImgLayer.nPrtDir = 1;
	g_PrtImgLayer.nValidClrMask = 0xFFFF;
	g_PrtImgLayer.fLayerDensity = 1;
	g_PrtImgLayer.nPrtFlag = 1;	//双向打印 bit[0] 控制单双向打印 bit1 Y反向打印

}

void InitJobInfo()
{
	//////////////////////Job信息
	ZeroMemory(&g_testJob, sizeof(PRTJOB_ITEM));
	g_testJob.nJobID = 0;
	CopyMemory(g_testJob.szJobName, "Scan Demo", 9);
	g_testJob.fPrtXPos = 100;
	g_testJob.fClipHeight = 0;
	g_testJob.fClipWidth = 0;
	g_testJob.fOutXdpi = 600;
	g_testJob.fOutYdpi = 600;
	g_testJob.nFileType = 0;
	g_testJob.nOutPixelBits = 1;
	
}

void InitCalibrationInfo()
{
	ZeroMemory(&g_Calbration, sizeof(PRTJOB_ITEM));
	g_Calbration.fPrtXPos = 10;
	g_Calbration.fPrtYPos = 0;
	g_Calbration.fStpSize = 0;
	g_Calbration.fxadjdpi = 600;
	g_Calbration.fXMaxPrtWidth = 600;
	g_Calbration.fXRunSpd = 10;
	g_Calbration.fYMaxPrtHeight = 600;
	g_Calbration.nAdjType = 0;
	g_Calbration.nCtrlValue = 0;
	g_Calbration.nGrayBits = 1;
	g_Calbration.nPrtDir = 1;
	
}

CNetScanDemoDlg::CNetScanDemoDlg(CWnd* pParent /*=NULL*/)
	: CDialogEx(CNetScanDemoDlg::IDD, pParent)
	, m_bCloseAutoCheck(FALSE)
	, m_szPrtFile(_T(""))
	, m_bEnableInkWacth(FALSE)
	, m_SocketStopEvent(FALSE, TRUE)
{
	m_hIcon = AfxGetApp()->LoadIcon(IDR_MAINFRAME);
	m_bJobStarted = false;
	m_bPrinting = false;
	m_bSocketLogEnabled = FALSE;
	m_bStopMonitor = false;
	m_lStopSocketServer = 1;
	m_lPythonProbeRequest = 0;
	m_lPythonProbeReply = 0;
	m_bCheckingPythonConnection = FALSE;
	m_bClosing = FALSE;
	m_nEncoderResetToken = 0;
	m_hEncoderResetOwner = INVALID_SOCKET;
	m_nEncoderResetResult = 0;
	m_bDeviceInitialized = FALSE;
	m_bAirInkDialogOpen = FALSE;
	m_bPressInkOutputUnknown = FALSE;
	m_hListenSocket = INVALID_SOCKET;
	m_pSocketServerThread = NULL;
	m_bSocketInitialized = FALSE;
	m_pSocketPressInkRequest = NULL;
	m_dwSocketPressInkStartTick = 0;
	m_dwSocketPressInkDuration = 0;
	m_bAutoPressInkEnabled = FALSE;
	m_bAutoPressInkActive = FALSE;
	m_dwAutoPressInkStartTick = 0;
	m_dwAutoPressInkNextTick = 0;
	m_nPrtRevColumn = 0;
	m_nPrtEncoderVal = 0;
	m_nJobImgLayerCnts=1;
	m_nCurrentDataChannelCount = 0;
	m_nCurrentPassCount = -1;
	m_nSinglePassLayerIndex = -1;
	m_nSinglePassIndex = -1;
	m_nSinglePassInitialCols = 0;
	m_bImageLoaded=FALSE;
	m_bFolderConfigApplied = FALSE;
	for(int c=0;c<MAX_COLORS;c++)
		m_pPrtData[c]=NULL;

}

void CNetScanDemoDlg::DoDataExchange(CDataExchange* pDX)
{
	CDialogEx::DoDataExchange(pDX);
	DDX_Control(pDX, IDC_STATIC_PRT_INFO, m_ListPrtInfo);
	DDX_Control(pDX, IDC_STATIC_VT_INFO, m_ListDrvInfo);
	DDX_Check(pDX, IDC_CHECK_CLOSE_VT_MONITOR, m_bCloseAutoCheck);
	DDX_Check(pDX, IDC_CHECK_CLOSE_VT_MONITOR2, m_bSocketLogEnabled);
	DDX_Control(pDX, IDC_STATIC_RIP_VIEW, m_ImgPreView);
	DDX_Control(pDX, IDC_STATIC_JOB_STATE_IMAGE, m_JobStateImage);
	DDX_Control(pDX, IDC_MFC_PRT_FILE_PATH, m_PrtFolderBrowse);
	DDX_Text(pDX, IDC_MFC_PRT_FILE_PATH, m_szPrtFile);
	DDX_Check(pDX, IDC_CHECK_INK_WATCH, m_bEnableInkWacth);
}

BEGIN_MESSAGE_MAP(CNetScanDemoDlg, CDialogEx)
	ON_WM_SYSCOMMAND()
	ON_WM_PAINT()
	ON_WM_QUERYDRAGICON()
	ON_BN_CLICKED(IDC_BUTTON_STARTJOB, &CNetScanDemoDlg::OnBnClickedButtonStartjob)
	ON_BN_CLICKED(IDC_BUTTON_LOADIMG, &CNetScanDemoDlg::OnBnClickedButtonLoadimg)
	ON_BN_CLICKED(IDC_BUTTON_LOADIMG2, &CNetScanDemoDlg::OnBnClickedButtonLoadimg2)
	ON_BN_CLICKED(IDC_BUTTON_RELOADWAVE, &CNetScanDemoDlg::OnBnClickedButtonReloadwave)
	ON_BN_CLICKED(IDC_BUTTON_VT_SET, &CNetScanDemoDlg::OnBnClickedButtonVtSet)
	ON_BN_CLICKED(IDC_BUTTON_CALI, &CNetScanDemoDlg::OnBnClickedButtonCali)
	ON_BN_CLICKED(IDC_BUTTON_SYS_PARAM, &CNetScanDemoDlg::OnBnClickedButtonSysParam)
	ON_BN_CLICKED(IDC_BUTTON_FLASH, &CNetScanDemoDlg::OnBnClickedButtonFlash)
	ON_BN_CLICKED(IDC_BUTTON_RESET_ENCODER, &CNetScanDemoDlg::OnBnClickedButtonResetEncoder)
	ON_EN_CHANGE(IDC_MFC_PRT_FILE_PATH, &CNetScanDemoDlg::OnEnChangeMfcPrtFilePath)
	ON_WM_DESTROY()
	ON_WM_TIMER()
	ON_BN_CLICKED(IDC_BUTTON_AIR_INK, &CNetScanDemoDlg::OnBnClickedButtonAirInk)
	ON_BN_CLICKED(IDC_BUTTON_ADIB_CTL, &CNetScanDemoDlg::OnBnClickedButtonAdibCtl)
	ON_BN_CLICKED(IDC_CHECK_INK_WATCH, &CNetScanDemoDlg::OnBnClickedCheckInkWatch)
	ON_BN_CLICKED(IDC_BUTTON1, &CNetScanDemoDlg::OnBnClickedButton1)
	ON_BN_CLICKED(IDC_BUTTON3, &CNetScanDemoDlg::OnBnClickedButton3)
	ON_BN_CLICKED(IDC_BUTTON4, &CNetScanDemoDlg::OnBnClickedButton4)
	ON_BN_CLICKED(IDC_BUTTON2, &CNetScanDemoDlg::OnBnClickedButton2)
	ON_BN_CLICKED(IDC_CHECK_CLOSE_VT_MONITOR, &CNetScanDemoDlg::OnBnClickedCheckCloseVtMonitor)
	ON_BN_CLICKED(IDC_CHECK_CLOSE_VT_MONITOR2, &CNetScanDemoDlg::OnBnClickedCheckCloseVtMonitor2)
	ON_STN_CLICKED(IDC_STATIC_RIP_VIEW, &CNetScanDemoDlg::OnStnClickedStaticRipView)
	ON_MESSAGE(WM_UPDATE_PASS_COUNT, &CNetScanDemoDlg::OnUpdatePassCount)
	ON_MESSAGE(WM_APPEND_PROCESS_LOG, &CNetScanDemoDlg::OnAppendProcessLog)
	ON_MESSAGE(WM_SOCKET_FLASH_CONTROL, &CNetScanDemoDlg::OnSocketFlashControl)
	ON_MESSAGE(WM_SOCKET_PRESS_INK_CONTROL, &CNetScanDemoDlg::OnSocketPressInkControl)
	ON_MESSAGE(WM_SOCKET_ENCODER_CONTROL, &CNetScanDemoDlg::OnSocketEncoderControl)
	ON_MESSAGE(WM_PRINT_JOB_FINISHED, &CNetScanDemoDlg::OnPrintJobFinished)
END_MESSAGE_MAP()


// CNetScanDemoDlg message handlers


void CNetScanDemoDlg::InitsysParam() {
	ZeroMemory(&g_sysParam, sizeof(RYUSR_PARAM));
}



void CNetScanDemoDlg::UpdateVTListInfo() {
	CRect rect; CString szTxt, szItem;
	HTREEITEM hRoot, hPrtItem, hDrvItem;
	int nTmpCnt = g_pSysInfo->clrph_info[0].nTmpQueryCnt;
	int nVolCnt = g_pSysInfo->clrph_info[0].nVolQueryCnt;
	int nSplit = 1;
	if (g_pSysInfo->clrph_info[0].nPhType == 19) // XAAR2001
		nSplit = 4;
    nVolCnt /= nSplit;
	if(g_pSysInfo->clrph_info[0].nPhType == 28)//s3200
	{
		nVolCnt =2;
	}
	
	int nCurIndex = 1;
	hRoot = m_ListDrvInfo.m_childTree.GetRootItem();
	hPrtItem = m_ListDrvInfo.m_childTree.GetChildItem(hRoot);
	for (int p = 0; p < MAX_MCP_CNT; p++) {
		if (g_pSysInfo->nMcpValidMask & (1 << p)) {
			hDrvItem = m_ListDrvInfo.m_childTree.GetChildItem(hPrtItem);
			for (int d = 0; d < MCP_DRV_CNT; d++) {
				if (g_pSysInfo->nMcpDrvLinkMask[p] & (1 << d)) {
					for (int s = 0; s < nSplit; s++) {
						for (int t = 0; t < nTmpCnt; t++) {
							szTxt.Format(_T("%.1f"), g_pSysInfo->sysDrvInfo[p][d].phinfo[0].fCurTemp[t]);
							m_ListDrvInfo.SetItemText(hDrvItem, nCurIndex, szTxt);
							nCurIndex++;
						}
						for (int v = 0; v < nVolCnt; v++) {
							szTxt.Format(_T("%.1f"), g_pSysInfo->sysDrvInfo[p][d].phinfo[0].fCurVol[s*nVolCnt + v]);
							m_ListDrvInfo.SetItemText(hDrvItem, nCurIndex, szTxt);
							nCurIndex++;
						}
						nCurIndex = 1;
						hDrvItem = m_ListDrvInfo.m_childTree.GetNextSiblingItem(hDrvItem);
					}
				}
			}
			hPrtItem = m_ListDrvInfo.m_childTree.GetNextSiblingItem(hPrtItem);
		}
	}

}

BOOL CNetScanDemoDlg::InitDeviceInfo()
{
	if (g_pSysInfo == NULL)
		return FALSE;
	int nTmpCount = g_pSysInfo->clrph_info[0].nTmpQueryCnt;
	int nVolCount = g_pSysInfo->clrph_info[0].nVolQueryCnt;
	int nSplit = 1;
	if (g_pSysInfo->clrph_info[0].nPhType == 19)
		nSplit = 4;

	if (g_pSysInfo->clrph_info[0].nPhType == 28)
	{
		nVolCount = 2;
	}
	CRect rect; CString szTxt, szItem;
	HTREEITEM hRoot, hPrtItem, hDrvItem;
	m_ListPrtInfo.GetClientRect(&rect);
	int nUnitWidth = rect.Width() / 8;
	m_ListPrtInfo.InsertColumn(0, _T("网络板卡"), LVCFMT_CENTER, nUnitWidth * 2, 0);
	m_ListPrtInfo.InsertColumn(1, _T("主卡"), LVCFMT_CENTER, nUnitWidth, 1);
	m_ListPrtInfo.InsertColumn(2, _T("设备号"), LVCFMT_CENTER, nUnitWidth, 2);
	m_ListPrtInfo.InsertColumn(3, _T("FPGA版本"), LVCFMT_CENTER, nUnitWidth, 3);
	m_ListPrtInfo.InsertColumn(4, _T("MCU版本"), LVCFMT_CENTER, nUnitWidth, 4);
	m_ListPrtInfo.InsertColumn(5, _T("Appmain版本"), LVCFMT_CENTER, nUnitWidth, 5);
	m_ListPrtInfo.InsertColumn(6, _T("连接掩码"), LVCFMT_CENTER, nUnitWidth, 6);
	int  nDrvIndex;
	CImageList m_imgBtns;
	hRoot = m_ListPrtInfo.m_childTree.InsertItem(_T("网络板"), 0, 0);
	for (int p = 0; p < MAX_MCP_CNT; p++) {
		if (g_pSysInfo->nMcpValidMask & (1 << p)) {
			szTxt = "";
			szItem.Format(_T("网络卡%d"), p + 1);
			szTxt += szItem;
			hPrtItem = m_ListPrtInfo.m_childTree.InsertItem(szTxt, 1, 1, hRoot, TVI_LAST);
			if (g_pSysInfo->nMaiMcpIndex == p) {
				szTxt.Format(_T("是"));
				m_ListPrtInfo.SetItemText(hPrtItem, 1, szTxt);
			}
			else {
				szTxt.Format(_T("否"));
				m_ListPrtInfo.SetItemText(hPrtItem, 1, szTxt);
			}
			szTxt.Format(_T("%08X"), g_pSysInfo->nMcpDeviceID[p]);
			m_ListPrtInfo.SetItemText(hPrtItem, 2, szTxt);
			szTxt.Format(_T("%08X"), g_pSysInfo->nMcpFpgaVer[p]);
			m_ListPrtInfo.SetItemText(hPrtItem, 3, szTxt);
			szTxt.Format(_T("%08X"), g_pSysInfo->nMcpMcuVersion[p]);
			m_ListPrtInfo.SetItemText(hPrtItem, 4, szTxt);
			szTxt.Format(_T("%08X"), g_pSysInfo->nMcpAppVersion[p]);
			m_ListPrtInfo.SetItemText(hPrtItem, 5, szTxt);
			szTxt.Format(_T("%08X"), g_pSysInfo->nMcpDrvLinkMask[p]);
			m_ListPrtInfo.SetItemText(hPrtItem, 6, szTxt);
			m_ListPrtInfo.m_childTree.Expand(hPrtItem, TVE_EXPAND);
		}
	}
	m_ListPrtInfo.m_childTree.Expand(hRoot, TVE_EXPAND);
	m_ListDrvInfo.GetClientRect(&rect);
	nVolCount /= nSplit;
	nUnitWidth = rect.Width() / (nTmpCount + nVolCount + 2 + 2);
	m_ListDrvInfo.InsertColumn(0, _T("网络板卡"), LVCFMT_CENTER, nUnitWidth * 2, 0);
	CString szText;
	for (int i = 0; i < nTmpCount; i++) {
		szText.Format(_T("温度T%d"), i);
		m_ListDrvInfo.InsertColumn(i + 1, szText, LVCFMT_CENTER, nUnitWidth, i + 1);
	}
	for (int i = 0; i < nVolCount; i++) {
		szText.Format(_T("电压V%d"), i);
		m_ListDrvInfo.InsertColumn(i + nTmpCount + 1, szText, LVCFMT_CENTER, nUnitWidth, i + 1 + nTmpCount);
	}
	int nCurIndex = nTmpCount + nVolCount + 1;
	m_ListDrvInfo.InsertColumn(nCurIndex, _T("fpga版本"), LVCFMT_CENTER, nUnitWidth, nCurIndex);
	m_ListDrvInfo.InsertColumn(nCurIndex + 1, _T("mcu版本"), LVCFMT_CENTER, nUnitWidth, nCurIndex + 1);
	hRoot = m_ListDrvInfo.m_childTree.InsertItem(_T("网络板"), 0, 0);
	for (int p = 0; p < MAX_MCP_CNT; p++) {
		if (g_pSysInfo->nMcpValidMask & (1 << p)) {
			szTxt = "";
			szItem.Format(_T("网络卡%d"), p + 1);
			szTxt += szItem;
			hPrtItem = m_ListDrvInfo.m_childTree.InsertItem(szTxt, 1, 1, hRoot, TVI_LAST);
			for (int d = 0; d < MCP_DRV_CNT; d++) {
				if (g_pSysInfo->nMcpDrvLinkMask[p] & (1 << d)) {
					for (int s = 0; s < nSplit; s++) {
						szTxt = "";
						if (s == 0)
							szTxt.Format(_T("驱动卡%d"), d + 1);
						hDrvItem = m_ListDrvInfo.m_childTree.InsertItem(szTxt, 1, 1, hPrtItem, TVI_LAST);
						for (int i = 0; i < nTmpCount; i++) {
							szText.Format(_T("%.1f"), g_pSysInfo->sysDrvInfo[p][d].phinfo[0].fCurTemp[i]);
							m_ListDrvInfo.SetItemText(hDrvItem, i + 1, szText);
						}
						nCurIndex = nTmpCount + 1;
						for (int i = 0; i < nVolCount; i++) {
							szText.Format(_T("%.1f"), g_pSysInfo->sysDrvInfo[p][d].phinfo[0].fCurVol[s * nVolCount + i]);
							m_ListDrvInfo.SetItemText(hDrvItem, nCurIndex + i, szText);
						}
						nCurIndex += nVolCount;
						szText.Format(_T("%x"), g_pSysInfo->sysDrvInfo[p][d].nFpgaVersion);
						m_ListDrvInfo.SetItemText(hDrvItem, nCurIndex, szText);
						nCurIndex += 1;
						szText.Format(_T("%x"), g_pSysInfo->sysDrvInfo[p][d].nFMVersion);
						m_ListDrvInfo.SetItemText(hDrvItem, nCurIndex, szText);
					}
					m_ListDrvInfo.m_childTree.Expand(hDrvItem, TVE_EXPAND);
				}
			}
			m_ListDrvInfo.m_childTree.Expand(hPrtItem, TVE_EXPAND);
		}
	}
	m_ListDrvInfo.m_childTree.Expand(hRoot, TVE_EXPAND);
	CWnd* pFilePath = GetDlgItem(IDC_MFC_PRT_FILE_PATH);
	if (pFilePath && m_ToolTip.Create(this, TTS_ALWAYSTIP))
	{
		m_ToolTip.AddTool(pFilePath,
			_T("请选择根文件夹。子文件夹按1、2、3...命名；每层图片按1.bmp、2.bmp、3.bmp...命名"));
		m_ToolTip.Activate(TRUE);
	}

	return TRUE;  // return TRUE unless you set the focus to a control
				  // 异常: OCX 属性页应返回 FALSE
}


void CNetScanDemoDlg::OnOK()
{
	if (m_bJobStarted || m_bPrinting)
	{
		AfxMessageBox(_T("请先停止打印任务，等待清理完成后再退出。"));
		return;
	}
	RestoreFolderPrintConfig();
	m_bClosing = TRUE;
	CDialogEx::OnOK();
}

void CNetScanDemoDlg::OnCancel()
{
	if (m_bJobStarted || m_bPrinting)
	{
		AfxMessageBox(_T("请先停止打印任务，等待清理完成后再退出。"));
		return;
	}
	RestoreFolderPrintConfig();
	m_bClosing = TRUE;
	CDialogEx::OnCancel();
}

BOOL CNetScanDemoDlg::PreTranslateMessage(MSG* pMsg)
{
	if (m_ToolTip.GetSafeHwnd())
	{
		m_ToolTip.RelayEvent(pMsg);
	}
	return CDialogEx::PreTranslateMessage(pMsg);
}

void CNetScanDemoDlg::InitSystem()
{
	EnableWindow(FALSE);
	CString szErrInfo;
	///执行设备连接
	USES_CONVERSION;
	int nResult=0;
	clock_t EndTime;
	clock_t StartTime;
	g_IsRoladWave = true;
	//CString AppmianRuteTemp = m_szAppPath  + "appmian";
	//char* AppmianRute = (char*)(AppmianRuteTemp.GetBuffer(0));
	//CString AppmianRute = m_szAppPath  + "appmian";
	DEV_OpenDevice(m_hWnd, (unsigned char*)(m_szAppPath.GetBuffer(0)));	//(unsigned char*)(LPCTSTR)m_szAppPath
	StartTime = clock();
	while (!DEV_DeviceIsConnected())
	{
		Sleep(500);
		nResult = DEV_DeviceIsConnected();
		EndTime = clock();
	//	break;
		if(EndTime - StartTime > 1000)
		{
			AfxMessageBox("板卡超时未连接");
			break;
		}
	}
		
	
	//初始化参数，需要在 DEV_InitDevice 之前执行		
	DEV_UpdateParam(&g_sysParam);
	//if(!DEV_UpdateParam(&g_sysParam))
	//{
		//AfxMessageBox("DEV_UpdateParam error");
	//}
	//初始化设备
    nResult = DEV_InitDevice(ZERO_POSITION);	//包含加载波形
	m_bDeviceInitialized = nResult >= 0;
	if (nResult < 0)
	{
		szErrInfo.Format(_T("[%d] >> 初始化设备失败"), nResult);
		AfxMessageBox(szErrInfo);
	}
	////获取设备当前状态信息，用来判断初始化状态
	g_pSysInfo = DEV_GetDeviceInfo();
	for (int c = 0; c < g_pSysInfo->nSysColors; c++) {
		for (int g = 0; g < MAX_GROUP; g++) {
			g_bPHValid[g_pSysInfo->nPhIDLKT[c][g]] = TRUE;
		}
	}
	for (int p = 0; p < MAX_MCP_CNT; p++) {
		for (int d = 0; d < MCP_DRV_CNT; d++) {
			if (g_pSysInfo->sysDrvInfo[p][d].nState == 1) {
				g_nPHType = g_pSysInfo->sysDrvInfo[p][d].phinfo[0].nPhType;
			}
		}
	}
	InitDeviceInfo();
	if(nResult>0){
	    AfxMessageBox(_T("初始化成功"));
	}
	AfxBeginThread(MonitorThread, this);
	//SetTimer(0x1000, 300, NULL);

	EnableWindow(TRUE);

}
typedef    BOOL(CALLBACK* LPRY_EXTFUN_RFIDOpen)(int);
LPRY_EXTFUN_RFIDOpen          RY_RFIDOpen = NULL;
BOOL CNetScanDemoDlg::OnInitDialog()
{
	CDialogEx::OnInitDialog();
	UpdateAutoPressInkButton();
	m_JobStateImage.LoadPngResource(IDB_PNG1);
	m_JobStateImage.ShowWindow(SW_HIDE);
	SetDlgItemText(IDC_STATIC_ImageInfo3, _T("PASS数量: --"));
	SetDlgItemText(IDC_STATIC_ImageInfo4, _T(""));
	SendDlgItemMessage(IDC_PROGRESS_singlePass, PBM_SETRANGE32, 0, 100);
	ResetSinglePassProgress();
	m_szImageInfo2Base = _T("请选择包含 1\\1.bmp 的打印根文件夹");
	m_nCurrentPassCount = -1;
	UpdateImageInfo2();
	SetDlgItemText(IDC_STATIC_REMAIN_COLS,
		_T("作业打印运行中: --    当前图层打印完成: --    剩余列数: --\r\n")
		_T("当前打印图层: --    当前图层PASS总数: --    当前打印PASS: --\r\n")
		_T("当前数据处理图层: --    打印数据总层数: --    X偏移: -- mm    Y偏移: -- mm"));
	// Add "About..." menu item to system menu.

	// IDM_ABOUTBOX must be in the system command range.
	ASSERT((IDM_ABOUTBOX & 0xFFF0) == IDM_ABOUTBOX);
	ASSERT(IDM_ABOUTBOX < 0xF000);

	CMenu* pSysMenu = GetSystemMenu(FALSE);
	if (pSysMenu != NULL)
	{
		BOOL bNameValid;
		CString strAboutMenu;
		bNameValid = strAboutMenu.LoadString(IDS_ABOUTBOX);
		ASSERT(bNameValid);
		if (!strAboutMenu.IsEmpty())
		{
			pSysMenu->AppendMenu(MF_SEPARATOR);
			pSysMenu->AppendMenu(MF_STRING, IDM_ABOUTBOX, strAboutMenu);
		}
	}
	CNetScanDemoApp* pApp = (CNetScanDemoApp*)AfxGetApp();
	if (pApp->LoadParam(&g_sysParam) < 0)
		InitsysParam();
	if (pApp->LoadJobParam() < 0)
		InitJobInfo();
	if (pApp->LoadLayerParam() <0)
		InitImgLayerInfo();
	m_PrtFolderBrowse.EnableFolderBrowseButton();

	if(pApp->LoadCalibrationParam() < 0)
	{
		InitCalibrationInfo();
	}
	// Set the icon for this dialog.  The framework does this automatically
	//  when the application's main window is not a dialog
	SetIcon(m_hIcon, TRUE);			// Set big icon
	SetIcon(m_hIcon, FALSE);		// Set small icon
	InitSystem();
	WriteProcessLog(this, _T("程序初始化完成，等待打印任务"));
	StartSocketServer();
	// TODO: Add extra initialization here

	return TRUE;  // return TRUE  unless you set the focus to a control
}

void CNetScanDemoDlg::OnSysCommand(UINT nID, LPARAM lParam)
{
	if ((nID & 0xFFF0) == IDM_ABOUTBOX)
	{
		CAboutDlg dlgAbout;
		dlgAbout.DoModal();
	}
	else
	{
		CDialogEx::OnSysCommand(nID, lParam);
	}
}

// If you add a minimize button to your dialog, you will need the code below
//  to draw the icon.  For MFC applications using the document/view model,
//  this is automatically done for you by the framework.

void CNetScanDemoDlg::OnPaint()
{
	if (IsIconic())
	{
		CPaintDC dc(this); // device context for painting

		SendMessage(WM_ICONERASEBKGND, reinterpret_cast<WPARAM>(dc.GetSafeHdc()), 0);

		// Center icon in client rectangle
		int cxIcon = GetSystemMetrics(SM_CXICON);
		int cyIcon = GetSystemMetrics(SM_CYICON);
		CRect rect;
		GetClientRect(&rect);
		int x = (rect.Width() - cxIcon + 1) / 2;
		int y = (rect.Height() - cyIcon + 1) / 2;

		// Draw the icon
		dc.DrawIcon(x, y, m_hIcon);
	}
	else
	{
		CDialogEx::OnPaint();
	}
}

// The system calls this function to obtain the cursor to display while the user drags
//  the minimized window.
HCURSOR CNetScanDemoDlg::OnQueryDragIcon()
{
	return static_cast<HCURSOR>(m_hIcon);
}
void CNetScanDemoDlg::UpdatePrtState(const PrtRunInfo& prtInfo)
{
	//	CWnd* pWnd=(CWnd*)GetDlgItem(IDC_BTN_PRINT);
	UpdateSinglePassProgress(prtInfo);
	CString szTxt;
	CString szRunInfo;
	CString szTotalLayers = _T("--");
	CString szPassInfo = _T("PASS数量: --");
	if (!m_PrintLayers.empty())
	{
		szTotalLayers.Format(_T("%d"), m_nJobImgLayerCnts);
	}
	if (m_nCurrentPassCount >= 0)
		szPassInfo.Format(_T("PASS数量: %d"), m_nCurrentPassCount);
	SetDlgItemText(IDC_STATIC_ImageInfo3, szPassInfo);
	UpdateImageInfo2();
	szRunInfo.Format(
		_T("作业打印运行中: %s    当前图层打印完成: %s    剩余列数: %u\r\n")
		_T("当前打印图层: %d    当前图层PASS总数: %d    当前打印PASS: %d\r\n")
		_T("当前数据处理图层: %d    打印数据总层数: %s    X偏移: %.3f mm    Y偏移: %.3f mm"),
		prtInfo.bJobPrtRuning ? _T("是") : _T("否"),
		prtInfo.bLayerPrtIsOver ? _T("是") : _T("否"),
		prtInfo.nRevPrtCols,
		prtInfo.nPrintLayerIndex,
		prtInfo.nLayerPassCount,
		prtInfo.nPrintPassIndex,
		prtInfo.nProcLayerIndex,
		static_cast<LPCTSTR>(szTotalLayers),
		g_PrtImgLayer.fPrtXOffet,
		g_PrtImgLayer.fPrtYOffet);
	SetDlgItemText(IDC_STATIC_REMAIN_COLS, szRunInfo);
	const UINT nJobStateImageResource = prtInfo.bJobPrtRuning ? IDB_PNG1 : IDB_PNG2;
	const BOOL bJobStateImageLoaded =
		m_JobStateImage.LoadPngResource(nJobStateImageResource);
	m_JobStateImage.ShowWindow(bJobStateImageLoaded ? SW_SHOW : SW_HIDE);
	switch (prtInfo.nPrtState)
	{
	case 0:
		szTxt.Format(_T("Royal 3DP Demo 当前编码位置：%08X"), m_nPrtEncoderVal);
		break;
	case 1:
		szTxt.Format(_T("打印 当前位置编码:%08X"), m_nPrtEncoderVal);
		break;
	case 2:
		szTxt.Format(_T("暂停 当前位置编码:%08X"), m_nPrtEncoderVal);
		break;
	case 3:
		szTxt = _T("闪喷");
		break;
	case 4:
		szTxt.Format(_T("Royal 3DP Demo 当前编码位置：%08X"), m_nPrtEncoderVal);
		break;
	}
	SetWindowText(szTxt);
}

void CNetScanDemoDlg::ResetSinglePassProgress()
{
	m_nSinglePassLayerIndex = -1;
	m_nSinglePassIndex = -1;
	m_nSinglePassInitialCols = 0;
	if (GetDlgItem(IDC_PROGRESS_singlePass) != NULL)
		SendDlgItemMessage(IDC_PROGRESS_singlePass, PBM_SETPOS, 0, 0);
}

void CNetScanDemoDlg::UpdateSinglePassProgress(const PrtRunInfo& prtInfo)
{
	if (!prtInfo.bJobPrtRuning ||
		prtInfo.nPrintLayerIndex < 0 || prtInfo.nPrintPassIndex < 0)
	{
		ResetSinglePassProgress();
		return;
	}

	const BOOL bNewPass =
		m_nSinglePassLayerIndex != prtInfo.nPrintLayerIndex ||
		m_nSinglePassIndex != prtInfo.nPrintPassIndex;
	if (bNewPass)
	{
		m_nSinglePassLayerIndex = prtInfo.nPrintLayerIndex;
		m_nSinglePassIndex = prtInfo.nPrintPassIndex;
		m_nSinglePassInitialCols = prtInfo.nRevPrtCols;
	}
	else
	{
		if (prtInfo.nRevPrtCols > m_nSinglePassInitialCols)
		{
			// PASS 刚切换时 SDK 可能先上报 0，随后才上报完整剩余列数。
			m_nSinglePassInitialCols = prtInfo.nRevPrtCols;
		}
	}

	int nRemainingPercent = 0;
	if (m_nSinglePassInitialCols > 0)
	{
		const unsigned int nRemainingCols = min(
			prtInfo.nRevPrtCols, m_nSinglePassInitialCols);
		nRemainingPercent = static_cast<int>(
			(static_cast<ULONGLONG>(nRemainingCols) * 100ULL) /
			m_nSinglePassInitialCols);
	}
	SendDlgItemMessage(
		IDC_PROGRESS_singlePass, PBM_SETPOS, nRemainingPercent, 0);
}

UINT CNetScanDemoDlg::MonitorThread(LPVOID lpvoid)
{
	PrtRunInfo prtInfo = {};

	UINT  nLastPrtState = 0xFF;
	DWORD dwTick = GetTickCount();
	DWORD dwChkTick = GetTickCount();
	//bool bstatus = false;
	CNetScanDemoDlg* pCtlDlg = (CNetScanDemoDlg*)lpvoid;
	while (!pCtlDlg->m_bStopMonitor)
	{

		 DEV_DeviceIsConnected();
		if (!IDP_GetPrintState(&prtInfo))
		{
			WriteProcessLog(pCtlDlg, _T("IDP_GetPrintState失败，本次状态不更新"));
			Sleep(100);
			continue;
		}
		if (prtInfo.nPrtState == 0 || prtInfo.nPrtState == 3)
		{
			if ((GetTickCount() - dwChkTick) > 200)
			{
				if (!pCtlDlg->m_bCloseAutoCheck)
				{
					g_pSysInfo = DEV_GetDeviceInfo();

					if(17 == g_pSysInfo->nHWInitResult && g_IsRoladWave)
					{
						AfxMessageBox("波形文件失败");
						g_IsRoladWave = false;
					}

					if (g_pSysInfo)
						pCtlDlg->UpdateVTListInfo();
					
					//pCtlDlg->ReDraw();
				}
				dwChkTick = GetTickCount();
			}
		}
		pCtlDlg->m_nPrtRevColumn = prtInfo.nRevPrtCols;
		pCtlDlg->m_nPrtEncoderVal = DEV_GetPrinterEncValue();
		if (1)
		{
			pCtlDlg->UpdatePrtState(prtInfo);
			nLastPrtState = prtInfo.nPrtState;
		}
		Sleep(100);
	}
	AfxEndThread(0, TRUE);
	return 0;
}
#include "CPrtJobDlg.h"
// 启动打印按钮
void CNetScanDemoDlg::OnBnClickedButtonStartjob()
{
	if (m_bCheckingPythonConnection || m_bClosing)
		return;
	WriteProcessLog(this, _T("按钮操作：%s"),
		m_bJobStarted ? _T("停止任务") : _T("启动任务"));	

	if (!m_bJobStarted)
	{
		// 停止后仍须等待工作线程清理及UI恢复，不能覆盖上一任务的参数快照。
		if (m_bPrinting)
			return;
		UpdateData(TRUE);
		CString szErr;
		if (!ScanPrintRoot(m_szPrtFile, szErr))
		{
			RestoreFolderPrintConfig();
			AfxMessageBox(szErr);
			return;
		}
		// 每次启动重新读取，支持同目录再次打印及选择目录后修改配置。
		if (!ApplyFolderPrintConfig(m_szPrtFile, szErr))
		{
			AfxMessageBox(szErr);
			return;
		}

		m_nJobImgLayerCnts = static_cast<int>(m_PrintLayers.size());
		WriteProcessLog(this, _T("文件夹检查完成：图层数=%d"), m_nJobImgLayerCnts);
		UpdateImageInfo2();

		CPrtJobDlg dlg;
		dlg.m_nImageLayerCount=m_nJobImgLayerCnts;
		if (dlg.DoModal() == IDOK) 
		{
			// Debug和Release均必须收到本次探测的Python回包，才允许启动SDK任务。
			if (!EnsurePythonCommunication() || m_bClosing)
			{
				RestoreFolderPrintConfig();
				return;
			}
			ResetSinglePassProgress();
			m_bJobStarted = true;
			// 从创建线程前一直保持到完成消息被UI处理，包含启动与停止清理阶段。
			m_bPrinting = true;
			m_bImageLoaded = FALSE;
			m_PrtFolderBrowse.EnableWindow(FALSE);
			GetDlgItem(IDC_BUTTON_LOADIMG)->EnableWindow(FALSE);
			GetDlgItem(IDC_BUTTON_LOADIMG2)->EnableWindow(FALSE);
			GetDlgItem(IDC_BUTTON_STARTJOB)->SetWindowText(_T("停止任务"));
			g_PrtImgLayer.nLayerIndex = -1;
			WriteProcessLog(this, _T("启动顺序打印线程：图层数=%d"), m_nJobImgLayerCnts);
			CWinThread* pPrintThread = AfxBeginThread(PrintThread, this,
				THREAD_PRIORITY_NORMAL, 0, CREATE_SUSPENDED);
			if (pPrintThread == NULL)
			{
				m_bJobStarted = false;
				m_bPrinting = false;
				RestoreFolderPrintConfig();
				UpdateButtonState();
				AfxMessageBox(_T("创建打印线程失败。"));
				return;
			}
			NotifySocketStartEvent(m_nJobImgLayerCnts);
			pPrintThread->ResumeThread();
			CNetScanDemoApp* pApp = (CNetScanDemoApp*)AfxGetApp();
			if (pApp) {
				pApp->SaveJobParam();
			}
		}
		else
		{
			RestoreFolderPrintConfig();
		}
	}
	else 
	{
		WriteProcessLog(this, _T("用户请求停止任务"));
		IDP_StopPrintJob();
		m_bJobStarted = false;
		ResetSinglePassProgress();
		GetDlgItem(IDC_BUTTON_STARTJOB)->SetWindowText(_T("正在停止..."));
		GetDlgItem(IDC_BUTTON_STARTJOB)->EnableWindow(FALSE);
	}
}

static BOOL ParsePositiveSequenceName(const CString& szName, int& nValue)
{
	if (szName.IsEmpty() || (szName.GetLength() > 1 && szName[0] == _T('0')))
		return FALSE;
	for (int i = 0; i < szName.GetLength(); ++i)
	{
		if (szName[i] < _T('0') || szName[i] > _T('9'))
			return FALSE;
	}

	const __int64 nParsed = _ttoi64(szName);
	if (nParsed < 1 || nParsed > (std::numeric_limits<int>::max)())
		return FALSE;
	nValue = static_cast<int>(nParsed);
	return TRUE;
}

static BOOL ReadBmpMetadata(const CString& szFilePath, LONG& nWidth, LONG& nHeight,
	LONG& nBytesPerLine, int& nDataSize, CString& szError)
{
	CFile file;
	if (!file.Open(szFilePath, CFile::modeRead | CFile::shareDenyNone))
	{
		szError.Format(_T("无法打开图片：\r\n%s"), static_cast<LPCTSTR>(szFilePath));
		return FALSE;
	}

	BITMAPFILEHEADER fileHeader = {};
	BITMAPINFOHEADER infoHeader = {};
	if (file.Read(&fileHeader, sizeof(fileHeader)) != sizeof(fileHeader) ||
		file.Read(&infoHeader, sizeof(infoHeader)) != sizeof(infoHeader) ||
		fileHeader.bfType != 0x4D42 || infoHeader.biSize < sizeof(BITMAPINFOHEADER))
	{
		szError.Format(_T("BMP 文件头无效：\r\n%s"), static_cast<LPCTSTR>(szFilePath));
		return FALSE;
	}
	if (infoHeader.biBitCount != 1 || infoHeader.biCompression != BI_RGB)
	{
		szError.Format(_T("仅支持未压缩的 1-bit BMP：\r\n%s"), static_cast<LPCTSTR>(szFilePath));
		return FALSE;
	}
	if (infoHeader.biWidth <= 0 || infoHeader.biHeight <= 0)
	{
		szError.Format(_T("BMP 宽度和高度必须为正数：\r\n%s"), static_cast<LPCTSTR>(szFilePath));
		return FALSE;
	}

	const ULONGLONG nLineBytes =
		(static_cast<ULONGLONG>(infoHeader.biWidth) + 31ULL) / 32ULL * 4ULL;
	const ULONGLONG nImageBytes = nLineBytes * static_cast<ULONGLONG>(infoHeader.biHeight);
	const ULONGLONG nFileLength = file.GetLength();
	const ULONGLONG nPaletteEnd = sizeof(BITMAPFILEHEADER) +
		static_cast<ULONGLONG>(infoHeader.biSize) + 2ULL * sizeof(RGBQUAD);
	if (nLineBytes > static_cast<ULONGLONG>((std::numeric_limits<LONG>::max)()) ||
		nImageBytes > static_cast<ULONGLONG>((std::numeric_limits<int>::max)()) ||
		fileHeader.bfOffBits < nPaletteEnd ||
		static_cast<ULONGLONG>(fileHeader.bfOffBits) + nImageBytes > nFileLength)
	{
		szError.Format(_T("BMP 像素数据长度无效或文件不完整：\r\n%s"),
			static_cast<LPCTSTR>(szFilePath));
		return FALSE;
	}

	nWidth = infoHeader.biWidth;
	nHeight = infoHeader.biHeight;
	nBytesPerLine = static_cast<LONG>(nLineBytes);
	nDataSize = static_cast<int>(nImageBytes);
	return TRUE;
}

static BOOL InspectLayerFolder(const CString& szFolderPath, int nLayerNumber,
	PrintLayerFolder& layer, CString& szError)
{
	std::vector<int> bmpNumbers;
	CFileFind finder;
	BOOL bWorking = finder.FindFile(szFolderPath + _T("\\*"));
	while (bWorking)
	{
		bWorking = finder.FindNextFile();
		if (finder.IsDots() || finder.IsDirectory())
			continue;
		const CString szName = finder.GetFileName();
		if (szName.GetLength() < 5 || szName.Right(4).CompareNoCase(_T(".bmp")) != 0)
			continue;

		int nBmpNumber = 0;
		if (!ParsePositiveSequenceName(szName.Left(szName.GetLength() - 4), nBmpNumber))
		{
			szError.Format(_T("第 %d 层包含未按正整数命名的 BMP：\r\n%s"),
				nLayerNumber, static_cast<LPCTSTR>(finder.GetFilePath()));
			return FALSE;
		}
		bmpNumbers.push_back(nBmpNumber);
	}
	finder.Close();

	if (bmpNumbers.empty())
	{
		szError.Format(_T("第 %d 层没有找到 1.bmp。\r\n目录：%s"),
			nLayerNumber, static_cast<LPCTSTR>(szFolderPath));
		return FALSE;
	}
	std::sort(bmpNumbers.begin(), bmpNumbers.end());
	if (bmpNumbers.size() > MAX_COLORS)
	{
		szError.Format(_T("第 %d 层有 %d 个颜色通道，超过 SDK 上限 %d。"),
			nLayerNumber, static_cast<int>(bmpNumbers.size()), MAX_COLORS);
		return FALSE;
	}
	for (size_t i = 0; i < bmpNumbers.size(); ++i)
	{
		if (bmpNumbers[i] != static_cast<int>(i) + 1)
		{
			szError.Format(_T("第 %d 层的 BMP 序号不连续，应从 1.bmp 开始依次递增。"),
				nLayerNumber);
			return FALSE;
		}
	}

	layer.szPath = szFolderPath;
	layer.nColorCount = static_cast<int>(bmpNumbers.size());
	layer.nWidth = 0;
	layer.nHeight = 0;
	layer.nBytesPerLine = 0;
	layer.nDataSize = 0;
	for (int i = 0; i < layer.nColorCount; ++i)
	{
		CString szBmpPath;
		szBmpPath.Format(_T("%s\\%d.bmp"), static_cast<LPCTSTR>(szFolderPath), i + 1);
		LONG nWidth = 0;
		LONG nHeight = 0;
		LONG nBytesPerLine = 0;
		int nDataSize = 0;
		if (!ReadBmpMetadata(szBmpPath, nWidth, nHeight, nBytesPerLine, nDataSize, szError))
			return FALSE;

		if (i == 0)
		{
			layer.nWidth = nWidth;
			layer.nHeight = nHeight;
			layer.nBytesPerLine = nBytesPerLine;
			layer.nDataSize = nDataSize;
		}
		else if (nWidth != layer.nWidth || nHeight != layer.nHeight)
		{
			szError.Format(
				_T("第 %d 层图片尺寸不一致。\r\n1.bmp：%ld x %ld\r\n%d.bmp：%ld x %ld"),
				nLayerNumber, layer.nWidth, layer.nHeight,
				i + 1, nWidth, nHeight);
			return FALSE;
		}
	}
	return TRUE;
}

BOOL CNetScanDemoDlg::ScanPrintRoot(const CString& szRootPath, CString& szError)
{
	m_PrintLayers.clear();
	CString szRoot = szRootPath;
	szRoot.Trim();
	while (szRoot.GetLength() > 3 &&
		(szRoot.Right(1) == _T("\\") || szRoot.Right(1) == _T("/")))
		szRoot = szRoot.Left(szRoot.GetLength() - 1);

	const DWORD dwAttributes = GetFileAttributes(szRoot);
	if (szRoot.IsEmpty() || dwAttributes == INVALID_FILE_ATTRIBUTES ||
		!(dwAttributes & FILE_ATTRIBUTE_DIRECTORY))
	{
		szError = _T("请选择有效的打印根文件夹。");
		return FALSE;
	}

	std::vector<int> folderNumbers;
	CFileFind finder;
	BOOL bWorking = finder.FindFile(szRoot + _T("\\*"));
	while (bWorking)
	{
		bWorking = finder.FindNextFile();
		if (finder.IsDots() || !finder.IsDirectory())
			continue;
		int nFolderNumber = 0;
		if (ParsePositiveSequenceName(finder.GetFileName(), nFolderNumber))
			folderNumbers.push_back(nFolderNumber);
	}
	finder.Close();

	if (folderNumbers.empty())
	{
		szError = _T("根文件夹中没有找到编号为 1 的图层子文件夹。");
		return FALSE;
	}
	std::sort(folderNumbers.begin(), folderNumbers.end());
	for (size_t i = 0; i < folderNumbers.size(); ++i)
	{
		if (folderNumbers[i] != static_cast<int>(i) + 1)
		{
			szError = _T("图层子文件夹序号不连续，应从 1 开始按 1、2、3...依次递增。");
			return FALSE;
		}
	}

	for (size_t i = 0; i < folderNumbers.size(); ++i)
	{
		CString szLayerPath;
		szLayerPath.Format(_T("%s\\%d"), static_cast<LPCTSTR>(szRoot), folderNumbers[i]);
		PrintLayerFolder layer = {};
		if (!InspectLayerFolder(szLayerPath, folderNumbers[i], layer, szError))
		{
			m_PrintLayers.clear();
			return FALSE;
		}
		m_PrintLayers.push_back(layer);
	}
	m_nCurrentDataChannelCount = m_PrintLayers.front().nColorCount;
	return TRUE;
}

void CNetScanDemoDlg::FreeLayerData()
{
	for (int i = 0; i < MAX_COLORS; ++i)
	{
		delete[] m_pPrtData[i];
		m_pPrtData[i] = NULL;
	}
	m_bImageLoaded = FALSE;
}

BOOL CNetScanDemoDlg::LoadLayerData(const PrintLayerFolder& layer, CString& szError)
{
	FreeLayerData();
	for (int i = 0; i < layer.nColorCount; ++i)
	{
		CString szBmpPath;
		szBmpPath.Format(_T("%s\\%d.bmp"), static_cast<LPCTSTR>(layer.szPath), i + 1);
		LONG nWidth = 0;
		LONG nHeight = 0;
		LONG nBytesPerLine = 0;
		int nDataSize = 0;
		if (!ReadBmpMetadata(szBmpPath, nWidth, nHeight, nBytesPerLine, nDataSize, szError))
		{
			FreeLayerData();
			return FALSE;
		}
		if (nWidth != layer.nWidth || nHeight != layer.nHeight ||
			nBytesPerLine != layer.nBytesPerLine || nDataSize != layer.nDataSize)
		{
			szError.Format(_T("打印前检测到图片尺寸发生变化：\r\n%s"),
				static_cast<LPCTSTR>(szBmpPath));
			FreeLayerData();
			return FALSE;
		}
		CFile file;
		if (!file.Open(szBmpPath, CFile::modeRead | CFile::shareDenyNone))
		{
			szError.Format(_T("打印前无法重新打开图片：\r\n%s"), static_cast<LPCTSTR>(szBmpPath));
			FreeLayerData();
			return FALSE;
		}

		BITMAPFILEHEADER fileHeader = {};
		BITMAPINFOHEADER infoHeader = {};
		RGBQUAD zeroColor = {};
		if (file.Read(&fileHeader, sizeof(fileHeader)) != sizeof(fileHeader) ||
			file.Read(&infoHeader, sizeof(infoHeader)) != sizeof(infoHeader))
		{
			szError.Format(_T("打印前读取 BMP 文件头失败：\r\n%s"), static_cast<LPCTSTR>(szBmpPath));
			FreeLayerData();
			return FALSE;
		}
		file.Seek(sizeof(BITMAPFILEHEADER) + infoHeader.biSize, CFile::begin);
		if (file.Read(&zeroColor, sizeof(zeroColor)) != sizeof(zeroColor))
		{
			szError.Format(_T("打印前读取 BMP 调色板失败：\r\n%s"), static_cast<LPCTSTR>(szBmpPath));
			FreeLayerData();
			return FALSE;
		}

		m_pPrtData[i] = new BYTE[layer.nDataSize];
		file.Seek(fileHeader.bfOffBits, CFile::begin);
		if (file.Read(m_pPrtData[i], layer.nDataSize) != static_cast<UINT>(layer.nDataSize))
		{
			szError.Format(_T("打印前读取 BMP 像素数据失败：\r\n%s"), static_cast<LPCTSTR>(szBmpPath));
			FreeLayerData();
			return FALSE;
		}

		if (RGB(zeroColor.rgbRed, zeroColor.rgbGreen, zeroColor.rgbBlue) == 0)
		{
			for (int n = 0; n < layer.nDataSize; ++n)
				m_pPrtData[i][n] = ~m_pPrtData[i][n];
		}
	}

	m_nPrtDataSize = layer.nDataSize;
	m_nCurrentDataChannelCount = layer.nColorCount;
	g_PrtImgLayer.nImgType = 0; // SDK format: BMP
	g_PrtImgLayer.nColorCnts = layer.nColorCount;
	g_PrtImgLayer.nBytesPerLine = layer.nBytesPerLine;
	g_PrtImgLayer.nHeight = layer.nHeight;
	g_PrtImgLayer.nWidth = layer.nWidth / g_PrtImgLayer.nGrayBits;
	// 有效颜色掩码对应设备颜色编号，并不等同于当前 BMP 数据通道数量。
	// 保持 SDK 示例使用的全颜色掩码，由 nColorCnts 决定传入的数据通道数。
	g_PrtImgLayer.nValidClrMask = 0xFFFF;
	m_bImageLoaded = TRUE;
	return TRUE;
}
#include "CImgLayerSetDlg.h"
void CNetScanDemoDlg::OnBnClickedButtonLoadimg()
{
	if (m_bCheckingPythonConnection || m_bClosing || m_bJobStarted || m_bPrinting)
		return;

	UpdateData();
	CImgLayerSetDlg dlg;
	if (dlg.DoModal() != IDOK)
		return;
	CNetScanDemoApp* pApp = (CNetScanDemoApp*)AfxGetApp();
	if (pApp)
	{
		// 允许查看/调整其他图层参数，但文件夹的临时值不能污染pmc.dat。
		PRTIMG_LAYER savedLayer = g_PrtImgLayer;
		if (m_bFolderConfigApplied)
		{
			if (m_OriginalFolderPrintConfig.hasXDpi)
				savedLayer.nXDPI = m_OriginalFolderPrintConfig.xdpi;
			if (m_OriginalFolderPrintConfig.hasYDpi)
				savedLayer.nYDPI = m_OriginalFolderPrintConfig.ydpi;
			if (m_OriginalFolderPrintConfig.hasInkRatio)
				savedLayer.nInkMultication = m_OriginalFolderPrintConfig.inkRatio;
			if (m_OriginalFolderPrintConfig.hasFeatherLevel)
				savedLayer.nFeatherMode = m_OriginalFolderPrintConfig.featherLevel;
		}
		pApp->SaveLayerParam(&savedLayer);
	}
	UpdatePreviewImageInfo();
}
//
//WriteDataThread
/********************************************
打印执行的处理
**********************************************/


bool teststtt = false;
using namespace std;

static LPCTSTR GetPassProcStateText(unsigned int nProcState)
{
	switch (nProcState)
	{
	case 0:
		return _T("数据处理阶段");
	case 1:
		return _T("源数据处理就绪");
	case 2:
		return _T("数据行列转换结束");
	case 3:
		return _T("数据已写入硬件");
	case 4:
		return _T("已添加到打印队列");
	case 5:
		return _T("打印结束");
	case 6:
		return _T("打印内存已释放");
	case 7:
		return _T("错误状态");
	default:
		return _T("未知状态");
	}
}


// 保留原有编码器判定，只增加诊断；不能用机械回程日志替代喷印同步条件。
static BOOL WaitForPassEncoder(CNetScanDemoDlg* pDlg, int nLayer, int nPass,
	BOOL bWaitForDeparture)
{
	const LPCTSTR pszStage = bWaitForDeparture ? _T("离开零位") : _T("返回零位左侧");
	const unsigned int nThreshold = ZERO_POSITION + (bWaitForDeparture ? 100 : 0);
	const DWORD dwStartTick = GetTickCount();
	DWORD dwLastLogTick = dwStartTick;
	unsigned int nEncoder = DEV_GetPrinterEncValue();
	const unsigned int nInitialEncoder = nEncoder;
	unsigned int nMinEncoder = nEncoder;
	unsigned int nMaxEncoder = nEncoder;
	WriteProcessLog(pDlg,
		_T("图层%d PASS %d：开始等待编码器%s，ENC=0x%08X (%u)，要求 %s 0x%08X (%u)，ZERO=0x%08X"),
		nLayer, nPass, pszStage, nEncoder, nEncoder,
		bWaitForDeparture ? _T(">") : _T("<="), nThreshold, nThreshold,
		static_cast<unsigned int>(ZERO_POSITION));

	while (pDlg->m_bJobStarted)
	{
		// 首次采样也参与判定，避免日志前观察到越界、日志后回程而漏掉该次越界。
		if (nEncoder < nMinEncoder)
			nMinEncoder = nEncoder;
		if (nEncoder > nMaxEncoder)
			nMaxEncoder = nEncoder;
		const DWORD dwNow = GetTickCount();
		const BOOL bReached = bWaitForDeparture
			? nEncoder > nThreshold : nEncoder <= nThreshold;
		if (bReached)
		{
			WriteProcessLog(pDlg,
				_T("图层%d PASS %d：编码器%s条件满足，ENC=0x%08X (%u)，耗时=%lu ms，采样范围=0x%08X~0x%08X"),
				nLayer, nPass, pszStage, nEncoder, nEncoder, dwNow - dwStartTick,
				nMinEncoder, nMaxEncoder);
			return TRUE;
		}
		if (dwNow - dwLastLogTick >= 1000)
		{
			WriteProcessLog(pDlg,
				_T("图层%d PASS %d：仍等待编码器%s，ENC=0x%08X (%u)，相对本阶段起点变化=%I64d，要求 %s 0x%08X，已等待=%lu ms，采样范围=0x%08X~0x%08X"),
				nLayer, nPass, pszStage, nEncoder, nEncoder,
				static_cast<__int64>(nEncoder) - nInitialEncoder,
				bWaitForDeparture ? _T(">") : _T("<="), nThreshold,
				dwNow - dwStartTick, nMinEncoder, nMaxEncoder);
			dwLastLogTick = dwNow;
		}
		Sleep(1);
		nEncoder = DEV_GetPrinterEncValue();
	}

	WriteProcessLog(pDlg,
		_T("图层%d PASS %d：任务停止，退出编码器%s等待，最后ENC=0x%08X (%u)"),
		nLayer, nPass, pszStage, nEncoder, nEncoder);
	return FALSE;
}

#define DP0(fmt) {TCHAR sOut[256];_stprintf_s(sOut,_T(fmt));OutputDebugString(sOut);} 
UINT  CNetScanDemoDlg::PrintThread(LPVOID pvoid)
{
	CNetScanDemoDlg* pdlg = (CNetScanDemoDlg*)pvoid;
	PrtRunInfo	RTinfo;CString szErr;int nPassCount;
	pdlg->m_bPrinting = true;
	LPPassDataItem pPrtPassDes = NULL;
	clock_t Start;
	clock_t End;
	char buf[1000] = {0};
	double cpu_time_used = 0;
	clock_t Start4;
	clock_t Start5;
	BOOL bAllLayersCompleted = TRUE;
	WriteProcessLog(pdlg, _T("调用 IDP_SartPrintJob"));
	const int nStartJobResult = IDP_SartPrintJob(&g_testJob);
	WriteProcessLog(pdlg, _T("IDP_SartPrintJob 返回=%d"), nStartJobResult);
	if (nStartJobResult < 0)
	{
		szErr.Format(_T("启动任务失败，错误号为：%d"), nStartJobResult);
		AfxMessageBox(szErr);
		// 由UI完成消息统一恢复临时参数并解除运行锁。
		pdlg->m_bJobStarted = false;
		pdlg->PostMessage(WM_PRINT_JOB_FINISHED, 0, 0);
		return -1;
	}

	for(int n=0;n<pdlg->m_nJobImgLayerCnts;n++)
	{
		if (!pdlg->m_bJobStarted)
		{
			bAllLayersCompleted = FALSE;
			break;
		}

		const PrintLayerFolder& layer = pdlg->m_PrintLayers[n];
		pdlg->PostMessage(
			WM_UPDATE_PASS_COUNT,
			static_cast<WPARAM>(static_cast<INT_PTR>(-1)),
			0);
		WriteProcessLog(pdlg, _T("开始读取第%d层：%s"),
			n + 1, static_cast<LPCTSTR>(layer.szPath));
		if (!pdlg->LoadLayerData(layer, szErr))
		{
			WriteProcessLog(pdlg, _T("第%d层读取失败：%s"), n + 1, static_cast<LPCTSTR>(szErr));
			AfxMessageBox(szErr);
			bAllLayersCompleted = FALSE;
			break;
		}

		LPBYTE pBmpFile[MAX_COLORS] = {};
		for (int i = 0; i < layer.nColorCount; ++i)
			pBmpFile[i] = pdlg->m_pPrtData[i];
		g_PrtImgLayer.nLayerIndex = n;
		WriteProcessLog(pdlg,
			_T("写入第%d层：颜色通道=%d，有效颜色掩码=0x%04X，尺寸=%ldx%ld，数据=%d字节/通道"),
			n + 1, layer.nColorCount, g_PrtImgLayer.nValidClrMask,
			layer.nWidth, layer.nHeight, layer.nDataSize);
		const int nWriteResult = IDP_WriteImgLayerData(
			&g_PrtImgLayer, pBmpFile, pdlg->m_nPrtDataSize);
		WriteProcessLog(pdlg, _T("IDP_WriteImgLayerData(图层%d) 返回=%d"), n, nWriteResult);
		if (nWriteResult != 1)
		{
			szErr.Format(_T("写入第 %d 层失败，错误码：%d"), n + 1, nWriteResult);
			AfxMessageBox(szErr);
			pdlg->FreeLayerData();
			bAllLayersCompleted = FALSE;
			break;
		}

		/*
		int  IDP_StartLayerPrint(int nLayerIndex);
		返回值定义：
		>0  返回PASS总数
		-1   图层数据未就绪
		-120000~-120016  初始化失败
		-121000                   板卡内存分区不足
		-122000                   启动数据分发线程失败
		*/
		WriteProcessLog(pdlg, _T("图层%d数据已写入，开始计算PASS"), n);
		nPassCount = IDP_StartLayerPrint(n);
		WriteProcessLog(pdlg, _T("IDP_StartLayerPrint(图层%d) 首次返回=%d"), n, nPassCount);

		int nLayerReadyWait = 0;
		while(nPassCount == -1 && pdlg->m_bJobStarted)
		{
			Sleep(1);
			nPassCount = IDP_StartLayerPrint(n);
			if (++nLayerReadyWait % 1000 == 0)
				WriteProcessLog(pdlg, _T("图层%d仍未就绪，等待%d秒"), n, nLayerReadyWait / 1000);
		}
		if (!pdlg->m_bJobStarted)
		{
			IDP_FreeImageLayer(n);
			pdlg->FreeLayerData();
			bAllLayersCompleted = FALSE;
			break;
		}
		WriteProcessLog(pdlg, _T("图层%d PASS计算结束，返回=%d"), n, nPassCount);
		pdlg->PostMessage(
			WM_UPDATE_PASS_COUNT,
			static_cast<WPARAM>(static_cast<INT_PTR>(nPassCount)),
			0);

		if(nPassCount>0)
		{
			pdlg->NotifySocketLayerStartEvent(n + 1);
			int Lentest = 0;
			for(int i=0;i<nPassCount;i++)
			{
				//Sleep(1000);
				Start4 = clock();
				//::OutputDebugString(_T("[RYZ] start IDP_GetPassItem3333333333333333333"));
				do
				{
					// SDK尚未返回PASS对象时也必须能停止，随后才能清理和恢复配置。
					if (!pdlg->m_bJobStarted)
					{
						pPrtPassDes = NULL;
						break;
					}
					//::OutputDebugString(_T("[RY] Start Query Pass!"));
					pPrtPassDes=::IDP_GetPassItem(n,i);
					//memset(buf,0,sizeof(buf));
					//sprintf(buf,"%s %d","[RY] End Query Pass!  ",pPrtPassDes->nProcState);
					//::OutputDebugString(_T("[RY] End Query Pass!"));
					if(pPrtPassDes)
					{
						if((pPrtPassDes->nProcState>2)&&(pPrtPassDes->nProcState<6))
						{
							//3,4,5状态都可以执行打印
							break;
						}
						if(!pdlg->m_bJobStarted)
						{
							//作业停止
							pPrtPassDes=NULL;
							break;
						}
					 }
					Start5 = clock();

					if(pPrtPassDes && Start5 - Start4 >  60 * 1000)
					{
						sprintf(buf,"%s %d  %d  %d","pPrtPassDes->nProcState ",pPrtPassDes->nProcState,pPrtPassDes->nLayerIndex,pPrtPassDes->nLayerPassIndex);
						AfxMessageBox(buf);
					}
				}
				while(1);//等待PASS就绪
				if (!pdlg->m_bJobStarted || !pPrtPassDes)
					break;
				//::OutputDebugString(_T("[RYZ] end IDP_GetPassItem3333333333333333333"));
				WriteProcessLog(pdlg, _T("PASS %d/%d就绪：状态=%s，步进=%d um，空=%d"),
					i + 1, nPassCount, GetPassProcStateText(pPrtPassDes->nProcState),
					pPrtPassDes->nStpVector, pPrtPassDes->bIsNullPass ? 1 : 0);
				const unsigned int nReadyEncoder = DEV_GetPrinterEncValue();
				WriteProcessLog(pdlg,
					_T("图层%d PASS %d：通知运动端前ENC=0x%08X (%u)，SDK打印方向=%d，SDK起喷编码位置=%u"),
					n + 1, i + 1, nReadyEncoder, nReadyEncoder,
					pPrtPassDes->bEncPrtDir ? 1 : 0, pPrtPassDes->nStartEncPos);
				pdlg->NotifySocketPassReadyEvent(i + 1, nPassCount,
					pPrtPassDes->nStpVector, pPrtPassDes->fYMinJetImgPos,
					pPrtPassDes->bIsNullPass);
				if (pPrtPassDes->bIsNullPass)
					continue;
				if(pPrtPassDes)
				{
					teststtt = pPrtPassDes->fYMinJetImgPos;
					cpu_time_used = static_cast<float>(pPrtPassDes->nStpVector);
					//sprintf(buf,"%s %f","pPrtPassDes->fYMinJetImgPos ",cpu_time_used);
					//AfxMessageBox(buf);
					
					
					/*if(i == 4)
					{
					sprintf(buf,"%s %f","第5pass累计步进量 =  ",pPrtPassDes->fYMinJetImgPos);
					AfxMessageBox(buf);
					}
					if(i == 5)
					{
					sprintf(buf,"%s %f","第6pass累计步进量 =  ",pPrtPassDes->fYMinJetImgPos);
					AfxMessageBox(buf);
					}*/
					//if(i == 4)
					
					const int nDoPassResult = ::IDP_DoPassPrint(pPrtPassDes);
					WriteProcessLog(pdlg, _T("IDP_DoPassPrint(PASS %d) 返回=%d"), i + 1, nDoPassResult);
					::OutputDebugString(_T("[RYZ] end IDP_DoPassPrint 44444444444444444444444"));



					// 依次等待越过正向门槛、返回零位左侧；每秒输出当前编码和采样范围。
					if (!WaitForPassEncoder(pdlg, n + 1, i + 1, TRUE) ||
						!WaitForPassEncoder(pdlg, n + 1, i + 1, FALSE))
					{
						break;
					}
					WriteProcessLog(pdlg, _T("图层%d PASS %d：编码器往返确认完成，准备处理下一PASS"),
						n + 1, i + 1);
				}
			}
				
		}
		else
		{
			szErr.Format(_T("图层处理错误。错误号：%dd"), nPassCount);
			AfxMessageBox(szErr);
			IDP_FreeImageLayer(n);
			pdlg->FreeLayerData();
			bAllLayersCompleted = FALSE;
			break;
		}
		IDP_FreeImageLayer(n);
		pdlg->FreeLayerData();
		WriteProcessLog(pdlg, _T("第%d层打印完成；准备读取下一层"), n + 1);
		if (!pdlg->m_bJobStarted)
		{
			bAllLayersCompleted = FALSE;
			break;
		}
	} //end for
	if (bAllLayersCompleted)
	{
		WriteProcessLog(pdlg, _T("全部图层处理结束，停止打印任务"));
		// 完成通知和提示移到UI清理之后，保证看到完成时参数已经恢复。
	}
	else
	{
		WriteProcessLog(pdlg, _T("打印任务已停止，未处理后续图层"));
	}
	::IDP_StopPrintJob();
	IDP_FreeImageLayer(-1);
	pdlg->FreeLayerData();

	pdlg->m_bJobStarted=false;//notify windows
	pdlg->PostMessage(WM_PRINT_JOB_FINISHED, bAllLayersCompleted ? 1 : 0, 0);
	AfxEndThread(0, TRUE);
	return 0;
}

LRESULT CNetScanDemoDlg::OnPrintJobFinished(WPARAM wParam, LPARAM lParam)
{
	UNREFERENCED_PARAMETER(lParam);
	RestoreFolderPrintConfig();
	m_bPrinting = false;
	ResetSinglePassProgress();
	UpdateButtonState();
	if (wParam != 0)
	{
		NotifySocketPrintJobCompletedEvent(m_nJobImgLayerCnts);
		AfxMessageBox(_T("打印完成"));
	}
	return 0;
}

void CNetScanDemoDlg::UpdateButtonState()
{
	//IDP_StopPrintJob();
	m_bJobStarted = false;
	CWnd* pWnd=GetDlgItem(IDC_BUTTON_STARTJOB);
	if(pWnd)
		pWnd->SetWindowText(m_bJobStarted?_T("结束任务"):_T("启动任务"));
	m_PrtFolderBrowse.EnableWindow(TRUE);
	GetDlgItem(IDC_BUTTON_LOADIMG)->EnableWindow(TRUE);
	GetDlgItem(IDC_BUTTON_LOADIMG2)->EnableWindow(TRUE);
	GetDlgItem(IDC_BUTTON_STARTJOB)->EnableWindow(TRUE);
}

#include "CRelaodWaveDlg.h"
void CNetScanDemoDlg::OnBnClickedButtonReloadwave()
{
	
	
	CReloadWaveDlg dlg;
	UINT nHeadData[8];
	CFile file;
	if (g_pSysInfo) {
		if (dlg.DoModal() == IDOK) {
			USES_CONVERSION;
			int nResult = DEV_ReloadWaveForm((1 << dlg.m_nColorIndex), (1 << dlg.m_nGroupIndex), T2A(dlg.m_szWavePath.GetBuffer(0)));
			g_IsRoladWave = true;
			if (nResult < 0)
			{
				//g_pSysInfo = DEV_GetDeviceInfo();
				if ((file.Open(T2A(dlg.m_szWavePath.GetBuffer(0)), CFile::modeRead)<=0))
				{
					//delete pDataBuf;
					//return -1;
				}
				file.Read(nHeadData, 8*sizeof(UINT));
				file.Close();
				if(nHeadData[5] != g_pSysInfo->nCustomerID)
				{
					AfxMessageBox("波形客户号和主板客户号不匹配或者波形设置可读了");
				}

				CString szErr;
				szErr.Format(_T("加载波形失败：%d"), nResult);
				AfxMessageBox(szErr);
			}
			else {
				AfxMessageBox(_T("加载成功"));
			}
			
		}
	}
}

#include "CVTSetDlg.h"
void CNetScanDemoDlg::OnBnClickedButtonVtSet()
{
	
	CVTSetDlg dlg;
	float fVoltage[33];
	if (dlg.DoModal() == IDOK) {
		//while(1)
		{
			for (int ph = 0; ph < MAX_PH_CNT;ph++) {
				if (g_bPHValid[ph]) {
					fVoltage[0] = g_sysParam.phctl_param[ph].fStdVoltage;
					CopyMemory(&fVoltage[1], g_sysParam.phctl_param[ph].fVoltage, sizeof(float) * 32);
					if(!MVT_UpdatePhVoltage(fVoltage, ph))
					{
						AfxMessageBox("设置电压失败");
					}
					if(!MVT_SetPhStdTemp(g_sysParam.phctl_param[ph].fDestTemp, ph))
					{
						AfxMessageBox("设置温度失败");
					}
				}
			}
			//Sleep(1000);
		}
		
		AfxMessageBox(_T("设置电压温度成功"));
	}
}

#include "CAdjParamDlg.h"
void CNetScanDemoDlg::OnBnClickedButtonCali()
{
	
	CAdjParamDlg dlg;
	if (dlg.DoModal() == IDOK) {
		if (!DEV_UpdateParam(&g_sysParam))
			AfxMessageBox(_T("更新参数失败"));
		else
			AfxMessageBox(_T("更新参数成功"));
	}
}

#include "CSysParamDlg.h"
void CNetScanDemoDlg::OnBnClickedButtonSysParam()
{
	
	CSysParamDlg dlg;
	if (dlg.DoModal() == IDOK) {
		if (!DEV_UpdateParam(&g_sysParam))
			AfxMessageBox(_T("更新参数失败"));
		else
			AfxMessageBox(_T("更新参数成功"));
	}
}


int CNetScanDemoDlg::ExecuteFlashToggle(BOOL bShowError, BOOL* pBeforeState, BOOL* pAfterState)
{
	if (pBeforeState != NULL)
		*pBeforeState = FALSE;
	if (pAfterState != NULL)
		*pAfterState = FALSE;

	PrtRunInfo runInfo = {};
	if (!IDP_GetPrintState(&runInfo))
	{
		WriteProcessLog(this, _T("闪喷控制失败：无法获取当前打印状态"));
		if (bShowError)
			AfxMessageBox(_T("获取打印状态失败"));
		return 1;
	}

	const BOOL bBeforeState = (runInfo.nPrtState == 3);
	const BOOL bAfterState = !bBeforeState;
	if (pBeforeState != NULL)
		*pBeforeState = bBeforeState;
	if (pAfterState != NULL)
		*pAfterState = bBeforeState;

	if (!IDP_FlashPrtCtl(bAfterState))
	{
		WriteProcessLog(this, _T("闪喷控制失败：当前=%s，目标=%s"),
			bBeforeState ? _T("开启") : _T("关闭"),
			bAfterState ? _T("开启") : _T("关闭"));
		if (bShowError)
			AfxMessageBox(_T("闪喷控制失败"));
		return 2;
	}

	if (pAfterState != NULL)
		*pAfterState = bAfterState;
	CWnd* pWnd = GetDlgItem(IDC_BUTTON_FLASH);
	if (pWnd != NULL)
		pWnd->SetWindowText(bAfterState ? _T("关闭闪喷") : _T("启动闪喷"));
	WriteProcessLog(this, _T("闪喷状态修改成功：%s -> %s"),
		bBeforeState ? _T("开启") : _T("关闭"),
		bAfterState ? _T("开启") : _T("关闭"));
	return 0;
}

void CNetScanDemoDlg::OnBnClickedButtonFlash()
{
	if (m_nEncoderResetToken != 0)
	{
		AfxMessageBox(_T("Python正在重置编码，不能切换闪喷。"));
		return;
	}
	ExecuteFlashToggle(TRUE, NULL, NULL);
}


BOOL CNetScanDemoDlg::ExecuteEncoderReset()
{
	const BOOL bResult = DEV_ResetPrinterEncValue(ZERO_POSITION);
	WriteProcessLog(this, _T("编码器复位%s：目标=0x%08X，当前=0x%08X"),
		bResult ? _T("成功") : _T("失败"), static_cast<unsigned int>(ZERO_POSITION),
		DEV_GetPrinterEncValue());
	return bResult;
}

void CNetScanDemoDlg::OnBnClickedButtonResetEncoder()
{
	// MFC本地按钮仍只复位编码器，不负责移动X轴。
	if (m_bClosing || m_bJobStarted || m_bPrinting || m_bCheckingPythonConnection ||
		m_nEncoderResetToken != 0)
	{
		AfxMessageBox(_T("当前正在打印、检查通信或执行Python重置编码流程，不能单独复位编码器。"));
		return;
	}
	if (!m_bDeviceInitialized || !DEV_DeviceIsConnected() || g_pSysInfo == NULL)
	{
		AfxMessageBox(_T("打印设备尚未初始化成功或已经断开，不能复位编码器。"));
		return;
	}
	if (!ExecuteEncoderReset())
		AfxMessageBox(_T("编码器复位失败。"));
}

BOOL CNetScanDemoDlg::ApplyFolderPrintConfig(const CString& szRootPath, CString& szError)
{
	// 只能在UI空闲时切换覆盖；先恢复，避免目录B继承目录A的临时值。
	RestoreFolderPrintConfig();
	CString szConfigPath = szRootPath;
	szConfigPath.Trim();
	szConfigPath.TrimRight(_T("\\/"));
	if (szConfigPath.IsEmpty())
		return TRUE;
	szConfigPath += _T("\\config.json");
	const DWORD nAttributes = ::GetFileAttributes(szConfigPath);
	if (nAttributes == INVALID_FILE_ATTRIBUTES)
	{
		const DWORD nError = ::GetLastError();
		if (nError == ERROR_FILE_NOT_FOUND || nError == ERROR_PATH_NOT_FOUND)
			return TRUE;
		szError.Format(_T("无法检查文件夹配置（错误%lu）：\r\n%s"),
			nError, static_cast<LPCTSTR>(szConfigPath));
		return FALSE;
	}
	if ((nAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
	{
		szError.Format(_T("config.json 必须是文件：\r\n%s"), static_cast<LPCTSTR>(szConfigPath));
		return FALSE;
	}

	FolderPrintConfig config;
	try
	{
		CFile file;
		CFileException error;
		if (!file.Open(szConfigPath, CFile::modeRead | CFile::shareDenyWrite, &error))
		{
			szError.Format(_T("无法读取文件夹配置：\r\n%s"), static_cast<LPCTSTR>(szConfigPath));
			return FALSE;
		}
		const ULONGLONG nLength = file.GetLength();
		if (nLength == 0 || nLength > 64 * 1024)
		{
			szError = _T("config.json 不能为空，且不能超过64KB。");
			return FALSE;
		}
		std::string text(static_cast<size_t>(nLength), '\0');
		if (file.Read(&text[0], static_cast<UINT>(nLength)) != nLength)
		{
			szError = _T("读取 config.json 不完整，请重新加载目录。");
			return FALSE;
		}
		std::string parseError;
		if (!FolderPrintConfigParser::Parse(text, config, parseError))
		{
			const CString szDetail(parseError.c_str());
			szError.Format(_T("文件夹配置无效：\r\n%s\r\n%s"),
				static_cast<LPCTSTR>(szConfigPath), static_cast<LPCTSTR>(szDetail));
			return FALSE;
		}
	}
	catch (CFileException* pError)
	{
		pError->Delete();
		szError.Format(_T("读取文件夹配置失败：\r\n%s"), static_cast<LPCTSTR>(szConfigPath));
		return FALSE;
	}
	if (!config.HasOverrides())
		return TRUE;

	m_OriginalFolderPrintConfig = config;
	m_OriginalFolderPrintConfig.xdpi = g_PrtImgLayer.nXDPI;
	m_OriginalFolderPrintConfig.ydpi = g_PrtImgLayer.nYDPI;
	m_OriginalFolderPrintConfig.inkRatio = g_PrtImgLayer.nInkMultication;
	m_OriginalFolderPrintConfig.featherLevel = g_PrtImgLayer.nFeatherMode;
	if (config.hasXDpi) g_PrtImgLayer.nXDPI = config.xdpi;
	if (config.hasYDpi) g_PrtImgLayer.nYDPI = config.ydpi;
	if (config.hasInkRatio) g_PrtImgLayer.nInkMultication = config.inkRatio;
	if (config.hasFeatherLevel) g_PrtImgLayer.nFeatherMode = config.featherLevel;
	m_bFolderConfigApplied = TRUE;
	WriteProcessLog(this, _T("文件夹临时设置：XDPI=%g，YDPI=%ld，墨量=%u，羽化等级=%u倍；来源：%s"),
		g_PrtImgLayer.nXDPI, g_PrtImgLayer.nYDPI, g_PrtImgLayer.nInkMultication, g_PrtImgLayer.nFeatherMode,
		static_cast<LPCTSTR>(szConfigPath));
	UpdatePreviewImageInfo();
	return TRUE;
}

void CNetScanDemoDlg::RestoreFolderPrintConfig()
{
	if (!m_bFolderConfigApplied)
		return;
	if (m_OriginalFolderPrintConfig.hasXDpi)
		g_PrtImgLayer.nXDPI = m_OriginalFolderPrintConfig.xdpi;
	if (m_OriginalFolderPrintConfig.hasYDpi)
		g_PrtImgLayer.nYDPI = m_OriginalFolderPrintConfig.ydpi;
	if (m_OriginalFolderPrintConfig.hasInkRatio)
		g_PrtImgLayer.nInkMultication = m_OriginalFolderPrintConfig.inkRatio;
	if (m_OriginalFolderPrintConfig.hasFeatherLevel)
		g_PrtImgLayer.nFeatherMode = m_OriginalFolderPrintConfig.featherLevel;
	m_bFolderConfigApplied = FALSE;
	WriteProcessLog(this, _T("已恢复原图层设置：XDPI=%g，YDPI=%ld，墨量=%u，羽化等级=%u倍"),
		g_PrtImgLayer.nXDPI, g_PrtImgLayer.nYDPI, g_PrtImgLayer.nInkMultication, g_PrtImgLayer.nFeatherMode);
	UpdatePreviewImageInfo();
}

void CNetScanDemoDlg::UpdatePreviewImageInfo()
{
	CString szPreviewFile = m_szPrtFile;
	szPreviewFile.TrimRight(_T("\\/"));
	szPreviewFile += _T("\\1\\1.bmp");
	LONG nWidth = 0, nHeight = 0, nBytesPerLine = 0;
	int nDataSize = 0;
	CString szError;
	if (!m_szPrtFile.IsEmpty() && ReadBmpMetadata(szPreviewFile,
		nWidth, nHeight, nBytesPerLine, nDataSize, szError))
	{
		if (g_PrtImgLayer.nXDPI > 0 && g_PrtImgLayer.nYDPI > 0)
			m_szImageInfo2Base.Format(_T("%ldx%ld X:%.3fmm Y:%.3fmm"), nWidth, nHeight,
				static_cast<double>(nWidth) / g_PrtImgLayer.nXDPI * 25.4,
				static_cast<double>(nHeight) / g_PrtImgLayer.nYDPI * 25.4);
		else
			m_szImageInfo2Base.Format(_T("%ldx%ld XDPI/YDPI无效"), nWidth, nHeight);
	}
	else
		m_szImageInfo2Base = _T("请选择包含 1\\1.bmp 的打印根文件夹");
	UpdateImageInfo2();
}

static bool SavePopularData(const CString& directory, const CString& path,
	const std::string& text)
{
	TCHAR tempPath[MAX_PATH] = {};
	if (!::GetTempFileName(directory, _T("pdt"), 0, tempPath))
		return false;
	try
	{
		CFile file(tempPath, CFile::modeWrite | CFile::shareExclusive);
		file.Write(text.data(), static_cast<UINT>(text.size()));
		file.Close();
		if (::MoveFileEx(tempPath, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
			return true;
	}
	catch (CFileException* error)
	{
		error->Delete();
	}
	::DeleteFile(tempPath);
	return false;
}

void CNetScanDemoDlg::OnBnClickedButtonLoadimg2()
{
	if (m_bCheckingPythonConnection || m_bClosing || m_bJobStarted || m_bPrinting)
		return;

	constexpr UINT maxPopularDataSize = 1024 * 1024;
	const CString configPath = m_szAppPath + _T("popularData.json");
	nlohmann::json config = nlohmann::json::object();
	try
	{
		CFile file;
		CFileException error;
		if (file.Open(configPath, CFile::modeRead | CFile::shareDenyWrite, &error))
		{
			const auto length = file.GetLength();
			if (length > maxPopularDataSize)
			{
				AfxMessageBox(_T("popularData.json 不能超过 1 MB。"));
				return;
			}
			std::string text(static_cast<size_t>(length), '\0');
			if (length != 0 && file.Read(&text[0], static_cast<UINT>(length)) != length)
			{
				AfxMessageBox(_T("无法完整读取 popularData.json。"));
				return;
			}
			config = nlohmann::json::parse(text, nullptr, false);
			if (!config.is_object())
			{
				AfxMessageBox(_T("popularData.json 必须是有效的 JSON 对象。"));
				return;
			}
		}
		else if (error.m_cause != CFileException::fileNotFound)
		{
			AfxMessageBox(_T("无法读取 popularData.json。"));
			return;
		}
	}
	catch (CFileException* error)
	{
		error->Delete();
		AfxMessageBox(_T("无法读取 popularData.json。"));
		return;
	}

	CString folderPath;
	const auto saved = config.find("statusImgPath");
	if (saved != config.end())
	{
		if (!saved->is_string())
		{
			AfxMessageBox(_T("popularData.json 中的 statusImgPath 必须是路径字符串。"));
			return;
		}
		const auto& utf8Path = saved->get_ref<const std::string&>();
		if (utf8Path.empty() || utf8Path.find('\0') != std::string::npos)
		{
			AfxMessageBox(_T("popularData.json 中的 statusImgPath 无效。"));
			return;
		}
		const CA2W widePath(utf8Path.c_str(), CP_UTF8);
		folderPath = CW2T(widePath);
		const DWORD attributes = ::GetFileAttributes(folderPath);
		if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY))
		{
			AfxMessageBox(_T("找不到 statusImgPath 指定的文件夹，请检查 popularData.json。"));
			return;
		}
	}
	else
	{
		CFolderPickerDialog picker(nullptr, OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR, this);
		picker.m_ofn.lpstrTitle = _T("选择喷头状态图的打印根文件夹");
		if (picker.DoModal() != IDOK)
			return;
		folderPath = picker.GetPathName();
		const CT2W widePath(folderPath);
		const CW2A utf8Path(widePath, CP_UTF8);
		config["statusImgPath"] = static_cast<const char*>(utf8Path);
		const std::string text = config.dump(2) + "\n";
		if (text.size() > maxPopularDataSize || !SavePopularData(m_szAppPath, configPath, text))
		{
			AfxMessageBox(_T("无法将 statusImgPath 保存到 popularData.json。"));
			return;
		}
	}

	// The single-line edit sends EN_CHANGE, reusing the normal folder loading path.
	m_PrtFolderBrowse.SetWindowText(folderPath);
}

void CNetScanDemoDlg::OnEnChangeMfcPrtFilePath()
{
	if (m_bCheckingPythonConnection || m_bClosing || m_bJobStarted || m_bPrinting)
		return;
	UpdateData();
	m_PrintLayers.clear();
	m_nCurrentDataChannelCount = 0;
	m_nCurrentPassCount = -1;
	CString szError;
	if (!ApplyFolderPrintConfig(m_szPrtFile, szError))
		WriteProcessLog(this, _T("加载文件夹配置失败：%s"), static_cast<LPCTSTR>(szError));
	CString szPreviewFile = m_szPrtFile;
	szPreviewFile.TrimRight(_T("\\/"));
	szPreviewFile += _T("\\1\\1.bmp");
	m_ImgPreView.ShowPreview(szPreviewFile);
	UpdatePreviewImageInfo();
	m_bImageLoaded = FALSE;
}


void CNetScanDemoDlg::OnDestroy()
{
	m_bClosing = TRUE;
	if (!m_bPrinting)
		RestoreFolderPrintConfig();
	StopAutoPressInk(TRUE);
	if (m_pSocketPressInkRequest != NULL)
	{
		KillTimer(SOCKET_PRESS_INK_TIMER_ID);
		MVT_SetOutPut(0, 0x8, false);
		m_pSocketPressInkRequest->nError = 5;
		SetEvent(m_pSocketPressInkRequest->hCompletedEvent);
		m_pSocketPressInkRequest = NULL;
		WriteProcessLog(this, _T("程序退出，Socket压墨已停止"));
	}
	StopSocketServer();
	m_bStopMonitor = TRUE;
	for(int c=0;c<MAX_COLORS;c++)
	{
		///if(m_pPrtData[c])
		//	delete m_pPrtData[c];
		//m_pPrtData[c]=NULL;
	}

	DEV_CloseDevice();
	CDialogEx::OnDestroy();

	// TODO: 在此处添加消息处理程序代码
}

static std::string FormatSocketReceivedData(const char* pData, int nLength)
{
	std::string result;
	result.reserve(static_cast<size_t>(nLength) * 2);
	for (int i = 0; i < nLength; ++i)
	{
		const unsigned char ch = static_cast<unsigned char>(pData[i]);
		if (ch == '\r')
			result += "\\r";
		else if (ch == '\n')
			result += "\\n";
		else if (ch == '\t')
			result += "\\t";
		else if (ch >= 0x20 && ch <= 0x7E)
			result += static_cast<char>(ch);
		else
		{
			char szHex[5] = {};
			sprintf_s(szHex, "\\x%02X", ch);
			result += szHex;
		}
	}
	return result;
}

void CNetScanDemoDlg::OnTimer(UINT_PTR nIDEvent)
{
	if (nIDEvent == SOCKET_PRESS_INK_TIMER_ID && m_pSocketPressInkRequest != NULL)
	{
		if (GetTickCount() - m_dwSocketPressInkStartTick >= m_dwSocketPressInkDuration)
		{
			KillTimer(SOCKET_PRESS_INK_TIMER_ID);
			SocketPressInkRequest* pRequest = m_pSocketPressInkRequest;
			m_pSocketPressInkRequest = NULL;
			m_bPressInkOutputUnknown = !MVT_SetOutPut(0, 0x8, false);
			pRequest->nError = m_bPressInkOutputUnknown ? 4 : 0;
			WriteProcessLog(this, pRequest->nError == 0
				? _T("Socket压墨完成：J62已关闭")
				: _T("Socket压墨结束，但关闭J62失败"));
			SetEvent(pRequest->hCompletedEvent);
		}
	}
	else if (nIDEvent == AUTO_PRESS_INK_TIMER_ID && m_bAutoPressInkEnabled)
	{
		const DWORD dwNow = GetTickCount();
		if (m_bAutoPressInkActive)
		{
			if (dwNow - m_dwAutoPressInkStartTick >= AUTO_PRESS_INK_DURATION_MS)
			{
				m_bAutoPressInkActive = FALSE;
				const BOOL bStopped = MVT_SetOutPut(0, 0x8, false);
				m_bPressInkOutputUnknown = !bStopped;
				WriteProcessLog(this, bStopped
					? _T("自动压墨完成：J62已关闭")
					: _T("自动压墨结束，但关闭J62失败"));
			}
		}
		else if (m_bJobStarted || m_bPrinting || m_pSocketPressInkRequest != NULL ||
			m_nEncoderResetToken != 0)
		{
			// 只有连续空闲满60秒才执行，打印或Socket压墨期间重新计算空闲时间。
			m_dwAutoPressInkNextTick = dwNow + AUTO_PRESS_INK_INTERVAL_MS;
		}
		else if (static_cast<LONG>(dwNow - m_dwAutoPressInkNextTick) >= 0)
		{
			if (MVT_SetOutPut(0, 0x8, true))
			{
				m_bAutoPressInkActive = TRUE;
				m_dwAutoPressInkStartTick = dwNow;
				m_dwAutoPressInkNextTick = dwNow + AUTO_PRESS_INK_INTERVAL_MS;
				WriteProcessLog(this, _T("自动压墨开始：J62打开，持续1秒"));
			}
			else
			{
				KillTimer(AUTO_PRESS_INK_TIMER_ID);
				m_bAutoPressInkEnabled = FALSE;
				WriteProcessLog(this, _T("自动压墨已停止：无法打开J62"));
				AfxMessageBox(_T("自动压墨启动失败：无法打开J62。"));
			}
		}
		UpdateAutoPressInkButton();
	}
	CDialogEx::OnTimer(nIDEvent);
}

void CNetScanDemoDlg::UpdateAutoPressInkButton()
{
	CWnd* pButton = GetDlgItem(IDC_BUTTON2);
	if (pButton == NULL)
		return;

	CString szText;
	if (!m_bAutoPressInkEnabled)
		szText = _T("闲置自动压墨");
	else if (m_bAutoPressInkActive)
		szText = _T("取消（压墨中）");
	else if (m_bJobStarted || m_bPrinting)
		szText = _T("取消（打印中）");
	else if (m_pSocketPressInkRequest != NULL)
		szText = _T("取消（等待）");
	else
	{
		const DWORD dwNow = GetTickCount();
		const LONG nRemainMilliseconds = static_cast<LONG>(m_dwAutoPressInkNextTick - dwNow);
		const DWORD nRemainSeconds = nRemainMilliseconds > 0
			? (static_cast<DWORD>(nRemainMilliseconds) + 999) / 1000
			: 0;
		szText.Format(_T("取消（%u秒）"), nRemainSeconds);
	}
	pButton->SetWindowText(szText);
}

void CNetScanDemoDlg::StopAutoPressInk(BOOL bDisableSchedule)
{
	if (bDisableSchedule)
	{
		KillTimer(AUTO_PRESS_INK_TIMER_ID);
		m_bAutoPressInkEnabled = FALSE;
	}
	if (m_bAutoPressInkActive)
	{
		m_bPressInkOutputUnknown = !MVT_SetOutPut(0, 0x8, false);
		m_bAutoPressInkActive = FALSE;
		WriteProcessLog(this, m_bPressInkOutputUnknown
			? _T("自动压墨取消，但关闭J62失败：禁止编码器复位，请检查输出并重新初始化设备")
			: _T("自动压墨已取消：J62已关闭"));
	}
	UpdateAutoPressInkButton();
}

void CNetScanDemoDlg::OnBnClickedButton2()
{
	if (m_bAutoPressInkEnabled)
	{
		StopAutoPressInk(TRUE);
		WriteProcessLog(this, _T("按钮操作：已关闭闲置自动压墨"));
		return;
	}

	m_bAutoPressInkEnabled = TRUE;
	m_bAutoPressInkActive = FALSE;
	m_dwAutoPressInkNextTick = GetTickCount() + AUTO_PRESS_INK_INTERVAL_MS;
	if (SetTimer(AUTO_PRESS_INK_TIMER_ID, 200, NULL) == 0)
	{
		m_bAutoPressInkEnabled = FALSE;
		UpdateAutoPressInkButton();
		AfxMessageBox(_T("无法启动自动压墨定时器。"));
		return;
	}
	WriteProcessLog(this, _T("按钮操作：已启用闲置自动压墨，每空闲60秒压墨1秒"));
	UpdateAutoPressInkButton();
}

#include "CAirInkDialog.h"
void CNetScanDemoDlg::OnBnClickedButtonAirInk()
{
	if (m_nEncoderResetToken != 0)
	{
		AfxMessageBox(_T("Python正在重置编码，不能打开墨路控制。"));
		return;
	}
	m_bAirInkDialogOpen = TRUE;
	CAirInkDialog inkDlg;
	inkDlg.DoModal();
	m_bAirInkDialogOpen = FALSE;
}

#include "CAdibCtrlDlg.h"
void CNetScanDemoDlg::OnBnClickedButtonAdibCtl()
{
	
	CAdibCtrlDlg adibDlg;
	adibDlg.DoModal();
}


void CNetScanDemoDlg::OnBnClickedCheckInkWatch()
{
	
	UpdateData();
	if (m_bEnableInkWacth)
		DEV_EnableInkWatch(TRUE, 0, 0);
	else
		DEV_EnableInkWatch(FALSE, 0, 0);
}


void CNetScanDemoDlg::OnBnClickedButton1()
{
	
	
	DEV_GenAllRegReport("D:\\ROYAL\\3DSCAN\\");
}


void CNetScanDemoDlg::OnBnClickedButton3()
{
	
	CString AppmianRuteTemp = m_szAppPath  + "appmain";
	char* AppmianRute = (char*)(AppmianRuteTemp.GetBuffer(0));
	DEV_UpdateAppFile(AppmianRute,0);
	
}


void CNetScanDemoDlg::OnBnClickedButton4()
{
	
	CString AppmianRuteTemp = m_szAppPath  + "soc_system.rbf";
	char* AppmianRute = (char*)(AppmianRuteTemp.GetBuffer(0));
	DEV_UpdateFpgaFile(AppmianRute,0);
	
}

void CNetScanDemoDlg::OnBnClickedCheckCloseVtMonitor()
{
	
}

void CNetScanDemoDlg::OnBnClickedCheckCloseVtMonitor2()
{
	UpdateData(TRUE);
	if (m_bSocketLogEnabled)
	{
		// 每次重新开启Log，从空白开始记录，不拼接上次显示的日志。
		m_szProcessLog.Empty();
		SetDlgItemText(IDC_STATIC_1111, _T(""));
	}
}

void CNetScanDemoDlg::OnStnClickedStaticRipView()
{
	
}

LRESULT CNetScanDemoDlg::OnUpdatePassCount(WPARAM wParam, LPARAM lParam)
{
	UNREFERENCED_PARAMETER(lParam);
	m_nCurrentPassCount = static_cast<int>(static_cast<INT_PTR>(wParam));
	CString szPassInfo = _T("PASS数量: --");
	if (m_nCurrentPassCount >= 0)
		szPassInfo.Format(_T("PASS数量: %d"), m_nCurrentPassCount);
	SetDlgItemText(IDC_STATIC_ImageInfo3, szPassInfo);

	return 0;
}

void CNetScanDemoDlg::UpdateImageInfo2()
{
	CString szImageInfo = m_szImageInfo2Base;
	if (!m_PrintLayers.empty())
	{
		CString szDataInfo;
		szDataInfo.Format(_T("    颜色通道数量: %d    数据总层数: %d"),
			m_nCurrentDataChannelCount,
			static_cast<int>(m_PrintLayers.size()));
		szImageInfo += szDataInfo;
	}
	else
	{
		szImageInfo += _T("    颜色通道数量: --    数据总层数: --");
	}
	SetDlgItemText(IDC_STATIC_ImageInfo2, szImageInfo);
}

LRESULT CNetScanDemoDlg::OnSocketEncoderControl(WPARAM wParam, LPARAM lParam)
{
	UNREFERENCED_PARAMETER(wParam);
	SocketEncoderRequest* pRequest = reinterpret_cast<SocketEncoderRequest*>(lParam);
	if (pRequest == NULL)
		return 0;
	const BOOL bOwnerMatches = m_nEncoderResetToken != 0 &&
		m_hEncoderResetOwner == pRequest->hOwner &&
		(m_nEncoderResetToken == pRequest->nToken ||
			(pRequest->action == ENCODER_RESET_CANCEL && pRequest->nToken == 0));

	// 释放预约即使在关闭时也允许；旧TOKEN的取消不能影响新流程。
	if (pRequest->action == ENCODER_RESET_CANCEL || pRequest->action == ENCODER_RESET_END)
	{
		if (bOwnerMatches)
		{
			if (pRequest->action == ENCODER_RESET_END && m_nEncoderResetResult != 1)
			{
				pRequest->pszError = "NOT_RESET";
				return 0;
			}
			WriteProcessLog(this, _T("Python重置编码流程%s，TOKEN=%ld，释放维护预约"),
				pRequest->action == ENCODER_RESET_END ? _T("完成") : _T("取消/断开"),
				m_nEncoderResetToken);
			m_nEncoderResetToken = 0;
			m_hEncoderResetOwner = INVALID_SOCKET;
			m_nEncoderResetResult = 0;
			if (!m_bClosing && !m_bCheckingPythonConnection)
			{
				GetDlgItem(IDC_BUTTON_STARTJOB)->EnableWindow(TRUE);
				GetDlgItem(IDC_BUTTON_RESET_ENCODER)->EnableWindow(TRUE);
			}
		}
		else if (pRequest->action == ENCODER_RESET_END)
			pRequest->pszError = "NOT_RESERVED";
		return 0;
	}

	if (m_bClosing || InterlockedCompareExchange(&m_lStopSocketServer, 0, 0) != 0)
	{
		pRequest->pszError = "STOPPING";
		return 0;
	}
	if (m_bJobStarted || m_bPrinting || m_bCheckingPythonConnection ||
		m_pSocketPressInkRequest != NULL || m_bAutoPressInkActive ||
		m_bAirInkDialogOpen || m_bPressInkOutputUnknown)
	{
		pRequest->pszError = "BUSY";
		return 0;
	}
	if (!m_bDeviceInitialized || !DEV_DeviceIsConnected() || g_pSysInfo == NULL)
	{
		pRequest->pszError = "NOT_READY";
		return 0;
	}
	LPPRINTER_INFO pInfo = DEV_GetDeviceInfo();
	if (pInfo == NULL)
	{
		pRequest->pszError = "NOT_READY";
		return 0;
	}
	if ((pInfo->nIoState[0] & 0x8) != 0)
	{
		pRequest->pszError = "BUSY";
		return 0;
	}
	if (pRequest->action == ENCODER_RESET_BEGIN)
	{
		if (bOwnerMatches)
			return 0; // 重复BEGIN不改变状态，但仍须重新确认设备就绪。
		if (m_nEncoderResetToken != 0)
		{
			pRequest->pszError = "BUSY";
			return 0;
		}
		m_nEncoderResetToken = pRequest->nToken;
		m_hEncoderResetOwner = pRequest->hOwner;
		m_nEncoderResetResult = 0;
		GetDlgItem(IDC_BUTTON_STARTJOB)->EnableWindow(FALSE);
		GetDlgItem(IDC_BUTTON_RESET_ENCODER)->EnableWindow(FALSE);
		WriteProcessLog(this, _T("Python重置编码已预约，TOKEN=%ld，等待X=0后执行复位；禁止启动打印"),
			pRequest->nToken);
		return 0;
	}
	if (!bOwnerMatches)
	{
		pRequest->pszError = "NOT_RESERVED";
		return 0;
	}
	// 缓存本次结果：迟到或重复的RESET不能在X返程时再次改变编码器零点。
	if (m_nEncoderResetResult == 0)
		m_nEncoderResetResult = ExecuteEncoderReset() ? 1 : -1;
	if (m_nEncoderResetResult != 1)
		pRequest->pszError = "FAILED";
	return 0;
}

LRESULT CNetScanDemoDlg::OnSocketFlashControl(WPARAM wParam, LPARAM lParam)
{
	UNREFERENCED_PARAMETER(wParam);
	SocketFlashResult* pResult = reinterpret_cast<SocketFlashResult*>(lParam);
	if (pResult == NULL)
		return 0;
	if (m_nEncoderResetToken != 0)
	{
		pResult->nError = 3;
		return 0;
	}
	if (m_bClosing || InterlockedCompareExchange(&m_lStopSocketServer, 0, 0) != 0)
	{
		pResult->nError = 2;
		return 0;
	}
	WriteProcessLog(this, _T("主线程执行Socket闪喷命令"));
	pResult->nError = ExecuteFlashToggle(FALSE,
		&pResult->bBeforeState, &pResult->bAfterState);
	return 0;
}

LRESULT CNetScanDemoDlg::OnSocketPressInkControl(WPARAM wParam, LPARAM lParam)
{
	SocketPressInkRequest* pRequest = reinterpret_cast<SocketPressInkRequest*>(lParam);
	if (pRequest == NULL)
		return 0;

	if (wParam == 1)
	{
		if (m_pSocketPressInkRequest == pRequest)
		{
			KillTimer(SOCKET_PRESS_INK_TIMER_ID);
			m_bPressInkOutputUnknown = !MVT_SetOutPut(0, 0x8, false);
			if (m_bPressInkOutputUnknown)
				pRequest->nError = 4;
			m_pSocketPressInkRequest = NULL;
			WriteProcessLog(this, m_bPressInkOutputUnknown
				? _T("Socket压墨取消，但关闭J62失败：禁止编码器复位，请检查输出并重新初始化设备")
				: _T("Socket压墨已取消，J62已强制关闭"));
		}
		return 0;
	}

	if (m_bClosing || InterlockedCompareExchange(&m_lStopSocketServer, 0, 0) != 0)
	{
		pRequest->nError = 3;
		SetEvent(pRequest->hCompletedEvent);
		return 0;
	}
	if (m_pSocketPressInkRequest != NULL || m_bAutoPressInkActive ||
		m_nEncoderResetToken != 0)
	{
		pRequest->nError = 2;
		WriteProcessLog(this, _T("Socket压墨命令被拒绝：当前正在执行其他压墨操作"));
		return 0;
	}
	if (!MVT_SetOutPut(0, 0x8, true))
	{
		pRequest->nError = 3;
		WriteProcessLog(this, _T("Socket压墨启动失败：无法打开J62"));
		return 0;
	}

	m_pSocketPressInkRequest = pRequest;
	m_dwSocketPressInkStartTick = GetTickCount();
	m_dwSocketPressInkDuration = static_cast<DWORD>(pRequest->fSeconds * 1000.0);
	if (SetTimer(SOCKET_PRESS_INK_TIMER_ID, 100, NULL) == 0)
	{
		m_bPressInkOutputUnknown = !MVT_SetOutPut(0, 0x8, false);
		m_pSocketPressInkRequest = NULL;
		pRequest->nError = m_bPressInkOutputUnknown ? 4 : 3;
		WriteProcessLog(this, _T("Socket压墨启动失败：无法创建定时器"));
		return 0;
	}
	WriteProcessLog(this, _T("Socket压墨已启动：J62打开，设定时间=%.3f秒"),
		pRequest->fSeconds);
	return 0;
}
LRESULT CNetScanDemoDlg::OnAppendProcessLog(WPARAM wParam, LPARAM lParam)
{
	UNREFERENCED_PARAMETER(wParam);
	CString* pMessage = reinterpret_cast<CString*>(lParam);
	if (pMessage == NULL)
		return 0;
	CString szMessage = *pMessage;
	delete pMessage;

	if (!m_bSocketLogEnabled)
		return 0;
	SYSTEMTIME timeNow;
	::GetLocalTime(&timeNow);
	CString szLine;
	szLine.Format(_T("[%02u:%02u:%02u.%03u] %s"), timeNow.wHour, timeNow.wMinute,
		timeNow.wSecond, timeNow.wMilliseconds, static_cast<LPCTSTR>(szMessage));
	if (!m_szProcessLog.IsEmpty())
		m_szProcessLog += _T("\r\n");
	m_szProcessLog += szLine;
	SetDlgItemText(IDC_STATIC_1111, m_szProcessLog);
	CWnd* pLogWnd = GetDlgItem(IDC_STATIC_1111);
	if (pLogWnd != NULL)
	{
		pLogWnd->SendMessage(EM_SETSEL, m_szProcessLog.GetLength(), m_szProcessLog.GetLength());
		pLogWnd->SendMessage(EM_SCROLLCARET, 0, 0);
	}
	return 0;
}

