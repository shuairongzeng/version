
//
// created by AheadLib
// github:https://github.com/strivexjun/AheadLib-x86-x64
//

#include <windows.h>
#include <Shlwapi.h>
#include <strsafe.h>

#pragma comment(lib, "Shlwapi.lib")
#pragma comment(lib, "User32.lib")

// ============================================================================
// vmplayerInject.dll 集成相关的类型定义和全局变量
// ============================================================================
typedef BOOL (WINAPI *PFNInjectInitialize)(void);
typedef VOID (WINAPI *PFNInjectUninitialize)(void);

static HMODULE g_hThisModule = NULL;
static HMODULE g_hVmplayerInject = NULL;
static PFNInjectInitialize g_pfnInjectInitialize = NULL;
static PFNInjectUninitialize g_pfnInjectUninitialize = NULL;
static DWORD g_vmplayerUiThreadId = 0;
static HHOOK g_vmplayerUiHook = NULL;
static volatile LONG g_vmplayerInitState = 0;  // 0=未初始化, 1=初始化中, 2=成功, -1=失败

static const WCHAR kVmplayerProcessName[] = L"vmplayer.exe";
static const WCHAR kVmplayerInjectDllName[] = L"vmplayerInject.dll";

#define WM_VMPLAYER_INJECT   (WM_APP + 0x523)

// ============================================================================
// 日志函数声明（实现在文件末尾）
// ============================================================================
static void Logf(LPCWSTR fmt, ...);

// ============================================================================
// 8个辅助函数声明
// ============================================================================
static BOOL BuildVmplayerInjectPath(LPTSTR pszPath, DWORD cchPath);
static BOOL LoadVmplayerInjectPayload();
static void UnloadVmplayerInjectPayload();
static DWORD ResolveVmplayerUiThreadId();
static void EnsureVmplayerHookRemoved();
static BOOL RequestVmplayerUiInitialization();
static LRESULT CALLBACK VmplayerGetMessageHookProc(int code, WPARAM wParam, LPARAM lParam);
static BOOL CALLBACK VmplayerEnumWindowsProc(HWND hwnd, LPARAM lParam);

#pragma comment(linker, "/EXPORT:GetFileVersionInfoA=_AheadLib_GetFileVersionInfoA,@1")
#pragma comment(linker, "/EXPORT:GetFileVersionInfoByHandle=_AheadLib_GetFileVersionInfoByHandle,@2")
#pragma comment(linker, "/EXPORT:GetFileVersionInfoExA=_AheadLib_GetFileVersionInfoExA,@3")
#pragma comment(linker, "/EXPORT:GetFileVersionInfoExW=_AheadLib_GetFileVersionInfoExW,@4")
#pragma comment(linker, "/EXPORT:GetFileVersionInfoSizeA=_AheadLib_GetFileVersionInfoSizeA,@5")
#pragma comment(linker, "/EXPORT:GetFileVersionInfoSizeExA=_AheadLib_GetFileVersionInfoSizeExA,@6")
#pragma comment(linker, "/EXPORT:GetFileVersionInfoSizeExW=_AheadLib_GetFileVersionInfoSizeExW,@7")
#pragma comment(linker, "/EXPORT:GetFileVersionInfoSizeW=_AheadLib_GetFileVersionInfoSizeW,@8")
#pragma comment(linker, "/EXPORT:GetFileVersionInfoW=_AheadLib_GetFileVersionInfoW,@9")
#pragma comment(linker, "/EXPORT:VerFindFileA=_AheadLib_VerFindFileA,@10")
#pragma comment(linker, "/EXPORT:VerFindFileW=_AheadLib_VerFindFileW,@11")
#pragma comment(linker, "/EXPORT:VerInstallFileA=_AheadLib_VerInstallFileA,@12")
#pragma comment(linker, "/EXPORT:VerInstallFileW=_AheadLib_VerInstallFileW,@13")
#pragma comment(linker, "/EXPORT:VerLanguageNameA=_AheadLib_VerLanguageNameA,@14")
#pragma comment(linker, "/EXPORT:VerLanguageNameW=_AheadLib_VerLanguageNameW,@15")
#pragma comment(linker, "/EXPORT:VerQueryValueA=_AheadLib_VerQueryValueA,@16")
#pragma comment(linker, "/EXPORT:VerQueryValueW=_AheadLib_VerQueryValueW,@17")


PVOID pfnAheadLib_GetFileVersionInfoA;
PVOID pfnAheadLib_GetFileVersionInfoByHandle;
PVOID pfnAheadLib_GetFileVersionInfoExA;
PVOID pfnAheadLib_GetFileVersionInfoExW;
PVOID pfnAheadLib_GetFileVersionInfoSizeA;
PVOID pfnAheadLib_GetFileVersionInfoSizeExA;
PVOID pfnAheadLib_GetFileVersionInfoSizeExW;
PVOID pfnAheadLib_GetFileVersionInfoSizeW;
PVOID pfnAheadLib_GetFileVersionInfoW;
PVOID pfnAheadLib_VerFindFileA;
PVOID pfnAheadLib_VerFindFileW;
PVOID pfnAheadLib_VerInstallFileA;
PVOID pfnAheadLib_VerInstallFileW;
PVOID pfnAheadLib_VerLanguageNameA;
PVOID pfnAheadLib_VerLanguageNameW;
PVOID pfnAheadLib_VerQueryValueA;
PVOID pfnAheadLib_VerQueryValueW;


static
HMODULE g_OldModule = NULL;

VOID WINAPI Free()
{
	if (g_OldModule)
	{
		FreeLibrary(g_OldModule);
	}
}


BOOL WINAPI Load()
{
	TCHAR tzPath[MAX_PATH] = { 0 };

	// 获取系统目录下的原始 version.dll
	if (!GetSystemDirectory(tzPath, MAX_PATH))
	{
		Logf(L"[Load] GetSystemDirectory 失败，err=%lu", GetLastError());
		return FALSE;
	}

	if (FAILED(StringCchCat(tzPath, MAX_PATH, TEXT("\\version.dll"))))
	{
		Logf(L"[Load] 路径拼接失败");
		return FALSE;
	}

	Logf(L"[Load] 尝试加载系统 DLL：%s", tzPath);
	g_OldModule = LoadLibrary(tzPath);
	if (!g_OldModule)
	{
		Logf(L"[Load] LoadLibrary(%s) 失败，err=%lu", tzPath, GetLastError());
		return FALSE;
	}

	Logf(L"[Load] 成功加载系统 DLL：%s (hModule=0x%p)", tzPath, g_OldModule);
	return TRUE;

}


FARPROC WINAPI GetAddress(PCSTR pszProcName)
{
	FARPROC fpAddress;
	CHAR szProcName[64] = { 0 };
	PCSTR pszDisplay = pszProcName;

	// 如果是序号导出，格式化为 "#序号"
	if (HIWORD(pszProcName) == 0)
	{
		wsprintfA(szProcName, "#%d", LOWORD(pszProcName));
		pszDisplay = szProcName;
	}

	fpAddress = GetProcAddress(g_OldModule, pszProcName);
	if (!fpAddress)
	{
		Logf(L"[GetAddress] GetProcAddress(%hs) 失败，err=%lu", pszDisplay, GetLastError());
		return NULL;  // 返回 NULL 而非 ExitProcess，让调用者决定如何处理
	}

	return fpAddress;
}

BOOL WINAPI Init()
{
	Logf(L"[Init] 开始解析系统 version.dll 的导出函数");

	// 使用宏简化重复代码，每个导出函数都检查是否成功获取
	#define FETCH_PROC(name) \
		do { \
			pfnAheadLib_##name = GetAddress(#name); \
			if (!pfnAheadLib_##name) { \
				Logf(L"[Init] 缺少必需导出：%hs", #name); \
				return FALSE; \
			} \
		} while (0)

	FETCH_PROC(GetFileVersionInfoA);
	FETCH_PROC(GetFileVersionInfoByHandle);
	FETCH_PROC(GetFileVersionInfoExA);
	FETCH_PROC(GetFileVersionInfoExW);
	FETCH_PROC(GetFileVersionInfoSizeA);
	FETCH_PROC(GetFileVersionInfoSizeExA);
	FETCH_PROC(GetFileVersionInfoSizeExW);
	FETCH_PROC(GetFileVersionInfoSizeW);
	FETCH_PROC(GetFileVersionInfoW);
	FETCH_PROC(VerFindFileA);
	FETCH_PROC(VerFindFileW);
	FETCH_PROC(VerInstallFileA);
	FETCH_PROC(VerInstallFileW);
	FETCH_PROC(VerLanguageNameA);
	FETCH_PROC(VerLanguageNameW);
	FETCH_PROC(VerQueryValueA);
	FETCH_PROC(VerQueryValueW);

	#undef FETCH_PROC

	Logf(L"[Init] 全部 17 个导出函数解析完毕");
	return TRUE;
}	

DWORD WINAPI ThreadProc(LPVOID lpThreadParameter)
{
	Logf(L"[ThreadProc] 注入工作线程启动，TID=%lu", GetCurrentThreadId());

	// 1. 加载 vmplayerInject.dll 并获取导出函数
	if (!LoadVmplayerInjectPayload())
	{
		Logf(L"[ThreadProc] LoadVmplayerInjectPayload 失败，放弃后续初始化");
		return 0;
	}

	// 2. 尝试在 vmplayer 的 UI 线程上初始化
	BOOL hooked = RequestVmplayerUiInitialization();

	// 3. 降级处理：未安装 Hook 时直接调用初始化，避免卡在无消息循环的线程
	if (!hooked && g_pfnInjectInitialize)
	{
		Logf(L"[ThreadProc] 未能安装 WH_GETMESSAGE，退化为当前线程初始化");
		if (InterlockedCompareExchange(&g_vmplayerInitState, 1, 0) == 0)
		{
			BOOL bResult = g_pfnInjectInitialize();
			Logf(L"[ThreadProc] 当前线程初始化结果=%d", bResult);
			InterlockedExchange(&g_vmplayerInitState, bResult ? 2 : -1);
		}
	}

	// 4. 等待初始化完成（最多10秒）
	for (int retry = 0; retry < 200; ++retry)
	{
		LONG state = g_vmplayerInitState;
		if (state == 2 || state == -1)
		{
			Logf(L"[ThreadProc] 初始化结束，state=%ld", state);
			break;
		}
		Sleep(50);
	}

	if (g_vmplayerInitState == 0 || g_vmplayerInitState == 1)
	{
		Logf(L"[ThreadProc] 等待超时，初始化可能未完成");
	}

	Logf(L"[ThreadProc] 注入工作线程退出");
	return 0;
}


BOOL APIENTRY DllMain(HMODULE hModule, DWORD dwReason, PVOID pvReserved)
{
	if (dwReason == DLL_PROCESS_ATTACH)
	{
		g_hThisModule = hModule;
		DisableThreadLibraryCalls(hModule);

		Logf(L"[DllMain] ATTACH: pid=%lu, hModule=0x%p", GetCurrentProcessId(), hModule);

		// 关键修改：如果 Load/Init 失败，返回 FALSE 阻止 DLL 加载
		if (!Load() || !Init())
		{
			Logf(L"[DllMain] Load/Init 失败，返回 FALSE 阻止加载");
			return FALSE;
		}

		// 获取当前进程名
		TCHAR szCurName[MAX_PATH] = { 0 };
		if (GetModuleFileName(NULL, szCurName, MAX_PATH))
		{
			PathStripPath(szCurName);
		}
		else
		{
			Logf(L"[DllMain] GetModuleFileName 失败，err=%lu", GetLastError());
		}

		Logf(L"[DllMain] 当前进程：%s", szCurName);

			//�Ƿ��ж�����������
		// 仅在 vmplayer.exe 中执行注入
		if (StrCmpI(szCurName, kVmplayerProcessName) == 0)
			{
				//���������̻߳�����������
			Logf(L"[DllMain] 匹配 vmplayer.exe，启动注入线程");
			HANDLE hThread = CreateThread(NULL, 0, ThreadProc, NULL, 0, NULL);
			if (hThread)
			{
				Logf(L"[DllMain] 注入线程创建成功，hThread=0x%p", hThread);
				CloseHandle(hThread);
			}
			else
			{
				Logf(L"[DllMain] CreateThread 失败，err=%lu", GetLastError());
			}
		}
		else
		{
			Logf(L"[DllMain] 进程名不匹配，跳过注入逻辑");
		}
	}
	else if (dwReason == DLL_PROCESS_DETACH)
	{
		Logf(L"[DllMain] DETACH: pid=%lu", GetCurrentProcessId());
		EnsureVmplayerHookRemoved();
		UnloadVmplayerInjectPayload();
		Free();
	}

	return TRUE;
}

EXTERN_C __declspec(naked) void __cdecl AheadLib_GetFileVersionInfoA(void)
{
	__asm jmp pfnAheadLib_GetFileVersionInfoA;
}

EXTERN_C __declspec(naked) void __cdecl AheadLib_GetFileVersionInfoByHandle(void)
{
	__asm jmp pfnAheadLib_GetFileVersionInfoByHandle;
}

EXTERN_C __declspec(naked) void __cdecl AheadLib_GetFileVersionInfoExA(void)
{
	__asm jmp pfnAheadLib_GetFileVersionInfoExA;
}

EXTERN_C __declspec(naked) void __cdecl AheadLib_GetFileVersionInfoExW(void)
{
	__asm jmp pfnAheadLib_GetFileVersionInfoExW;
}

EXTERN_C __declspec(naked) void __cdecl AheadLib_GetFileVersionInfoSizeA(void)
{
	__asm jmp pfnAheadLib_GetFileVersionInfoSizeA;
}

EXTERN_C __declspec(naked) void __cdecl AheadLib_GetFileVersionInfoSizeExA(void)
{
	__asm jmp pfnAheadLib_GetFileVersionInfoSizeExA;
}

EXTERN_C __declspec(naked) void __cdecl AheadLib_GetFileVersionInfoSizeExW(void)
{
	__asm jmp pfnAheadLib_GetFileVersionInfoSizeExW;
}

EXTERN_C __declspec(naked) void __cdecl AheadLib_GetFileVersionInfoSizeW(void)
{
	__asm jmp pfnAheadLib_GetFileVersionInfoSizeW;
}

EXTERN_C __declspec(naked) void __cdecl AheadLib_GetFileVersionInfoW(void)
{
	__asm jmp pfnAheadLib_GetFileVersionInfoW;
}

EXTERN_C __declspec(naked) void __cdecl AheadLib_VerFindFileA(void)
{
	__asm jmp pfnAheadLib_VerFindFileA;
}

EXTERN_C __declspec(naked) void __cdecl AheadLib_VerFindFileW(void)
{
	__asm jmp pfnAheadLib_VerFindFileW;
}

EXTERN_C __declspec(naked) void __cdecl AheadLib_VerInstallFileA(void)
{
	__asm jmp pfnAheadLib_VerInstallFileA;
}

EXTERN_C __declspec(naked) void __cdecl AheadLib_VerInstallFileW(void)
{
	__asm jmp pfnAheadLib_VerInstallFileW;
}

EXTERN_C __declspec(naked) void __cdecl AheadLib_VerLanguageNameA(void)
{
	__asm jmp pfnAheadLib_VerLanguageNameA;
}

EXTERN_C __declspec(naked) void __cdecl AheadLib_VerLanguageNameW(void)
{
	__asm jmp pfnAheadLib_VerLanguageNameW;
}

EXTERN_C __declspec(naked) void __cdecl AheadLib_VerQueryValueA(void)
{
	__asm jmp pfnAheadLib_VerQueryValueA;
}

EXTERN_C __declspec(naked) void __cdecl AheadLib_VerQueryValueW(void)
{
	__asm jmp pfnAheadLib_VerQueryValueW;
}


// ============================================================================
// 8个辅助函数的实现
// ============================================================================

/**
 * 构建 vmplayerInject.dll 的完整路径
 * 逻辑：与 version.dll 在同一目录下
 */
static BOOL BuildVmplayerInjectPath(LPTSTR pszPath, DWORD cchPath)
{
	if (!pszPath || cchPath == 0)
	{
		Logf(L"[BuildPath] 无效参数");
		return FALSE;
	}

	HMODULE hSelf = g_hThisModule ? g_hThisModule : GetModuleHandle(TEXT("version.dll"));
	if (!hSelf)
	{
		Logf(L"[BuildPath] GetModuleHandle 失败，err=%lu", GetLastError());
		return FALSE;
	}

	DWORD copied = GetModuleFileName(hSelf, pszPath, cchPath);
	if (copied == 0 || copied == cchPath)
	{
		Logf(L"[BuildPath] GetModuleFileName 失败或缓冲区不足，err=%lu", GetLastError());
		return FALSE;
	}

	if (!PathRemoveFileSpec(pszPath))
	{
		Logf(L"[BuildPath] PathRemoveFileSpec 失败");
		return FALSE;
	}

	if (!PathAppend(pszPath, kVmplayerInjectDllName))
	{
		Logf(L"[BuildPath] PathAppend 失败");
		return FALSE;
	}

	Logf(L"[BuildPath] 注入 DLL 路径：%s", pszPath);
	return TRUE;
}

/**
 * 加载 vmplayerInject.dll 并获取导出函数指针
 */
static BOOL LoadVmplayerInjectPayload()
{
	if (g_hVmplayerInject)
	{
		Logf(L"[LoadPayload] vmplayerInject.dll 已加载，跳过");
		return TRUE;
	}

	TCHAR szDllPath[MAX_PATH] = { 0 };
	if (!BuildVmplayerInjectPath(szDllPath, MAX_PATH))
	{
		Logf(L"[LoadPayload] 构建路径失败");
		return FALSE;
	}

	Logf(L"[LoadPayload] 加载 %s", szDllPath);
	HMODULE hPayload = LoadLibrary(szDllPath);
	if (!hPayload)
	{
		Logf(L"[LoadPayload] LoadLibrary 失败，err=%lu", GetLastError());
		return FALSE;
	}

	PFNInjectInitialize pfnInit = (PFNInjectInitialize)GetProcAddress(hPayload, "InjectInitialize");
	PFNInjectUninitialize pfnUninit = (PFNInjectUninitialize)GetProcAddress(hPayload, "InjectUninitialize");

	if (!pfnInit || !pfnUninit)
	{
		Logf(L"[LoadPayload] 缺少导出函数：InjectInitialize=%p, InjectUninitialize=%p", pfnInit, pfnUninit);
		FreeLibrary(hPayload);
		return FALSE;
	}

	g_hVmplayerInject = hPayload;
	g_pfnInjectInitialize = pfnInit;
	g_pfnInjectUninitialize = pfnUninit;

	Logf(L"[LoadPayload] 成功加载 vmplayerInject.dll，hModule=0x%p", hPayload);
	return TRUE;
}

/**
 * 卸载 vmplayerInject.dll
 */
static void UnloadVmplayerInjectPayload()
{
	if (g_pfnInjectUninitialize && g_hVmplayerInject)
	{
		Logf(L"[UnloadPayload] 调用 InjectUninitialize");
		__try
		{
			g_pfnInjectUninitialize();
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			Logf(L"[UnloadPayload] InjectUninitialize 触发异常，code=0x%08lX", GetExceptionCode());
		}
		g_pfnInjectUninitialize = NULL;
	}

	if (g_hVmplayerInject)
	{
		Logf(L"[UnloadPayload] FreeLibrary vmplayerInject.dll");
		FreeLibrary(g_hVmplayerInject);
		g_hVmplayerInject = NULL;
	}

	g_pfnInjectInitialize = NULL;
}

/**
 * 枚举窗口回调，寻找 vmplayer 的主 UI 线程
 */
static BOOL CALLBACK VmplayerEnumWindowsProc(HWND hwnd, LPARAM lParam)
{
	DWORD pid = 0;
	DWORD tid = GetWindowThreadProcessId(hwnd, &pid);
	if (pid != GetCurrentProcessId())
	{
		return TRUE; // 继续枚举
	}

	// 只关心顶层可见窗口
	DWORD style = (DWORD)GetWindowLongPtr(hwnd, GWL_STYLE);
	if ((style & WS_CHILD) || !IsWindowVisible(hwnd))
	{
		return TRUE;
	}

	// 找到一个候选线程，记录下来
	DWORD* pThreadId = reinterpret_cast<DWORD*>(lParam);
	*pThreadId = tid;
	Logf(L"[EnumWindows] 命中候选窗口 hwnd=0x%p tid=%lu", hwnd, tid);

	return TRUE; // 继续枚举以找到最佳匹配
}

/**
 * 解析 vmplayer 的 UI 线程 ID
 */
static DWORD ResolveVmplayerUiThreadId()
{
	DWORD threadId = 0;
	// 短时重试，给 vmplayer 主窗口创建时间（约 3 秒）
	for (int i = 0; i < 30 && threadId == 0; ++i)
	{
		EnumWindows(VmplayerEnumWindowsProc, reinterpret_cast<LPARAM>(&threadId));
		if (threadId)
			break;
		Sleep(100);
	}

	if (threadId == 0)
	{
		threadId = GetCurrentThreadId();
		Logf(L"[ResolveUiThread] 未找到 UI 窗口，降级使用当前线程 tid=%lu", threadId);
	}
	else
	{
		Logf(L"[ResolveUiThread] 选定 UI 线程 tid=%lu", threadId);
	}

	return threadId;
}

/**
 * 确保移除 WH_GETMESSAGE Hook
 */
static void EnsureVmplayerHookRemoved()
{
	if (g_vmplayerUiHook)
	{
		Logf(L"[EnsureHook] 解除 WH_GETMESSAGE hook");
		UnhookWindowsHookEx(g_vmplayerUiHook);
		g_vmplayerUiHook = NULL;
	}
}

/**
 * Hook 回调：拦截 WM_VMPLAYER_INJECT 消息，在 UI 线程初始化
 */
static LRESULT CALLBACK VmplayerGetMessageHookProc(int code, WPARAM wParam, LPARAM lParam)
{
	if (code == HC_ACTION)
	{
		MSG* pMsg = reinterpret_cast<MSG*>(lParam);
		if (pMsg && pMsg->message == WM_VMPLAYER_INJECT)
		{
			Logf(L"[HookProc] 收到 WM_VMPLAYER_INJECT，准备初始化");

			// 使用原子操作防止重复初始化
			if (InterlockedCompareExchange(&g_vmplayerInitState, 1, 0) == 0)
			{
				Logf(L"[HookProc] 状态 0→1，开始调用 InjectInitialize");

				if (g_pfnInjectInitialize)
				{
					BOOL bResult = FALSE;
					__try
					{
						bResult = g_pfnInjectInitialize();
					}
					__except (EXCEPTION_EXECUTE_HANDLER)
					{
						Logf(L"[HookProc] InjectInitialize 触发异常，code=0x%08lX", GetExceptionCode());
						InterlockedExchange(&g_vmplayerInitState, -1);
						EnsureVmplayerHookRemoved();
						return CallNextHookEx(g_vmplayerUiHook, code, wParam, lParam);
					}

					Logf(L"[HookProc] InjectInitialize 返回=%d", bResult);
					InterlockedExchange(&g_vmplayerInitState, bResult ? 2 : -1);
				}
				else
				{
					Logf(L"[HookProc] g_pfnInjectInitialize 为 NULL");
					InterlockedExchange(&g_vmplayerInitState, -1);
				}

				// 初始化完成后移除 Hook
				EnsureVmplayerHookRemoved();
			}
			else
			{
				Logf(L"[HookProc] 状态非0，已经有其他线程在初始化");
			}
		}
	}

	return CallNextHookEx(g_vmplayerUiHook, code, wParam, lParam);
}

/**
 * 请求在 vmplayer UI 线程上初始化
 */
static BOOL RequestVmplayerUiInitialization()
{
	g_vmplayerUiThreadId = ResolveVmplayerUiThreadId();
	if (g_vmplayerUiThreadId == 0)
	{
		Logf(L"[RequestInit] UI 线程 ID 解析失败");
		return FALSE;
	}

	// 如果解析结果是当前线程，通常没有消息循环，直接返回让上层走回退初始化
	if (g_vmplayerUiThreadId == GetCurrentThreadId())
	{
		Logf(L"[RequestInit] 解析到当前线程，无消息循环，跳过 Hook");
		return FALSE;
	}

	Logf(L"[RequestInit] 安装 WH_GETMESSAGE hook 到 tid=%lu", g_vmplayerUiThreadId);
	g_vmplayerUiHook = SetWindowsHookEx(
		WH_GETMESSAGE,
		VmplayerGetMessageHookProc,
		NULL,
		g_vmplayerUiThreadId
	);

	if (!g_vmplayerUiHook)
	{
		Logf(L"[RequestInit] SetWindowsHookEx 失败，err=%lu", GetLastError());
		return FALSE;
	}

	Logf(L"[RequestInit] Hook 安装成功，投递 WM_VMPLAYER_INJECT 到 tid=%lu", g_vmplayerUiThreadId);
	if (!PostThreadMessage(g_vmplayerUiThreadId, WM_VMPLAYER_INJECT, 0, 0))
	{
		Logf(L"[RequestInit] PostThreadMessage 失败，err=%lu", GetLastError());
		EnsureVmplayerHookRemoved();
		return FALSE;
	}
	return TRUE;
}


// ============================================================================
// 线程安全日志函数实现
// ============================================================================

static INIT_ONCE g_LogInitOnce = INIT_ONCE_STATIC_INIT;
static CRITICAL_SECTION g_LogLock;
static const WCHAR kVmplayerLogPath[] = L"C:\\Users\\ADMINI~1\\AppData\\Local\\Temp\\vmplayer_inject.log";

static BOOL CALLBACK InitLogLock(PINIT_ONCE, PVOID, PVOID*)
{
	InitializeCriticalSection(&g_LogLock);
	return TRUE;
}

/**
 * 线程安全的日志函数
 * 输出到：1) OutputDebugString（DebugView 可见）  2) %TEMP%\vmplayer_inject.log
 */
static void Logf(LPCWSTR fmt, ...)
{
	// 初始化临界区（仅执行一次）
	InitOnceExecuteOnce(&g_LogInitOnce, InitLogLock, NULL, NULL);

	EnterCriticalSection(&g_LogLock);

	// 格式化输出字符串
	WCHAR buffer[1024] = { 0 };
	va_list args;
	va_start(args, fmt);
	StringCchVPrintfW(buffer, ARRAYSIZE(buffer), fmt, args);
	va_end(args);

	// 1. 输出到 OutputDebugString（DebugView 可见）
	WCHAR debugLine[1152] = { 0 };
	if (SUCCEEDED(StringCchPrintfW(debugLine, ARRAYSIZE(debugLine), L"[version-hook] %s\r\n", buffer)))
	{
		OutputDebugStringW(debugLine);
	}
	else
	{
		OutputDebugStringW(L"[version-hook] ");
		OutputDebugStringW(buffer);
	}

	// 2. 追加写入日志文件
	HANDLE hFile = CreateFileW(
		kVmplayerLogPath,
		FILE_APPEND_DATA,
		FILE_SHARE_READ | FILE_SHARE_WRITE,
		NULL,
		OPEN_ALWAYS,
		FILE_ATTRIBUTE_NORMAL,
		NULL
	);

	if (hFile != INVALID_HANDLE_VALUE)
	{
		// 转换为 UTF-8 写入文件
		char utf8[4096] = { 0 };
		int bytes = WideCharToMultiByte(CP_UTF8, 0, buffer, -1, utf8, sizeof(utf8) - 3, NULL, NULL);
		if (bytes > 0)
		{
			utf8[bytes - 1] = '\r';
			utf8[bytes] = '\n';
			utf8[bytes + 1] = '\0';

			DWORD written = 0;
			WriteFile(hFile, utf8, bytes + 1, &written, NULL);
		}

		CloseHandle(hFile);
	}

	LeaveCriticalSection(&g_LogLock);
}

