
// NetScanDemo.h : main header file for the PROJECT_NAME application
//

#pragma once

#ifndef __AFXWIN_H__
	#error "include 'stdafx.h' before including this file for PCH"
#endif

#include "resource.h"		// main symbols


// CNetScanDemoApp:
// See NetScanDemo.cpp for the implementation of this class
//
class CNetScanDemoApp : public CWinApp
{
public:
	CNetScanDemoApp();

// Overrides
public:
	CString m_szAppPath;
	virtual BOOL InitInstance();
public:
	int LoadParam(LPRYUSR_PARAM lparam);
	int SaveParam(LPRYUSR_PARAM lparam);
	int SaveLayerParam(const PRTIMG_LAYER* pLayer = NULL);
	int SaveJobParam();
	int SaveCalibrationParam();
	int LoadLayerParam();
	int LoadJobParam();
	int LoadCalibrationParam();
	
// Implementation

	DECLARE_MESSAGE_MAP()
};

extern CNetScanDemoApp theApp;