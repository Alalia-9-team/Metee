#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <wtsapi32.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <vector>
#include <map>
#include <string>
#include <algorithm>
#include <cstdio>
#include <cstdint>
#pragma comment(lib,"user32.lib")
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"advapi32.lib")
#pragma comment(lib,"wtsapi32.lib")
#pragma comment(lib,"shlwapi.lib")
#pragma comment(lib,"version.lib")
#pragma comment(lib,"ole32.lib")
#pragma comment(linker,"/SUBSYSTEM:WINDOWS")

typedef uint64_t u64;
typedef std::wstring W;
typedef std::map<W,u64> M;
struct Day{W date;M apps;};

static const wchar_t*MUTEX=L"Metee_1";
static const wchar_t*CLS=L"MeteeW";
static const wchar_t*RUNKEY=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t*RUNVAL=L"Metee";

static std::vector<Day> gDays;
static W gData,gExe,gApp,gLastDate;
static u64 gLastTick;
static int64_t gLastWall;
static bool gLocked,gDirty,gShown;
static int gSaveCnt;
static HWND gWnd;
static HFONT gFont;
static std::map<W,W> gCache;

static u64 ActiveMs(){ULONGLONG t=0;QueryUnbiasedInterruptTime(&t);return t/10000;}
static W Fmt(u64 s){wchar_t b[32];swprintf_s(b,L"%02llu:%02llu:%02llu",s/3600,s/60%60,s%60);return b;}
static W FmtDate(const SYSTEMTIME*s){wchar_t b[80];
 if(GetDateFormatW(LOCALE_USER_DEFAULT,DATE_SHORTDATE,s,0,b,80)>0)return b;
 swprintf_s(b,L"%04d/%02d/%02d",s->wYear,s->wMonth,s->wDay);return b;}
static W Today(){SYSTEMTIME s;GetLocalTime(&s);return FmtDate(&s);}
static int64_t WallSec(const SYSTEMTIME&s){FILETIME f;if(!SystemTimeToFileTime(&s,&f))return 0;
 ULARGE_INTEGER u;u.LowPart=f.dwLowDateTime;u.HighPart=f.dwHighDateTime;return u.QuadPart/10000000;}

static Day&FindDay(const W&d){for(auto i=gDays.rbegin();i!=gDays.rend();++i)if(i->date==d)return*i;
 gDays.push_back({d,{}});return gDays.back();}
static M*TodayApps(){W t=Today();for(auto i=gDays.rbegin();i!=gDays.rend();++i)if(i->date==t)return&i->apps;return nullptr;}
static void AddTime(const W&d,const W&a,u64 s){if(a.empty()||!s)return;FindDay(d).apps[a]+=s;gDirty=true;}

static W DataDir(){wchar_t p[MAX_PATH];
 if(SUCCEEDED(SHGetFolderPathW(0,CSIDL_LOCAL_APPDATA,0,0,p))){W d=W(p)+L"\\Metee";CreateDirectoryW(d.c_str(),0);return d;}
 return L".";}

static W Friendly(const W&path){
 auto it=gCache.find(path);if(it!=gCache.end())return it->second;
 W f;DWORD dm;DWORD sz=GetFileVersionInfoSizeW(path.c_str(),&dm);
 if(sz){std::vector<BYTE>b(sz);if(GetFileVersionInfoW(path.c_str(),0,sz,b.data())){
  struct L{WORD l,c;};L*lp=0;UINT ts=0;
  if(VerQueryValueW(b.data(),L"\\VarFileInfo\\Translation",(void**)&lp,&ts)&&ts>=4){
   wchar_t k[128];swprintf_s(k,L"\\StringFileInfo\\%04x%04x\\FileDescription",lp->l,lp->c);
   wchar_t*d=0;UINT ds=0;if(VerQueryValueW(b.data(),k,(void**)&d,&ds)&&ds&&d&&*d)f=d;}}}
 if(f.empty()){f=PathFindFileNameW(path.c_str());
  if(f.size()>4&&!_wcsicmp(f.c_str()+f.size()-4,L".exe"))f.resize(f.size()-4);}
 return gCache[path]=f;}

static W Foreground(){
 HWND h=GetForegroundWindow();if(!h)return L"";
 wchar_t c[128];GetClassNameW(h,c,128);
 static const wchar_t*IGN[]={L"Progman",L"WorkerW",L"Shell_TrayWnd",L"Shell_SecondaryTrayWnd",L"MultitaskingViewFrame"};
 for(auto x:IGN)if(!wcscmp(c,x))return L"";
 DWORD pid;GetWindowThreadProcessId(h,&pid);if(!pid)return L"";
 HANDLE p=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,0,pid);if(!p)return L"";
 wchar_t path[MAX_PATH];DWORD ps=MAX_PATH;W r;
 if(QueryFullProcessImageNameW(p,0,path,&ps)&&_wcsicmp(PathFindFileNameW(path),L"LockApp.exe"))r=Friendly(path);
 CloseHandle(p);return r;}

static void Commit(const W&app,u64 now,const SYSTEMTIME&st,int64_t wl,const W&today){
 if(!gLastTick)return;
 u64 d=(now>=gLastTick?now-gLastTick:0)/1000;if(!d)return;
 if(today!=gLastDate){
  int64_t wd=wl-gLastWall;
  bool ok=gLastWall&&wd>=0&&(u64)wd+2>=d&&(u64)wd<=d+2;
  if(ok){u64 mid=(u64)st.wHour*3600+st.wMinute*60+st.wSecond,nd=mid<d?mid:d;
   AddTime(gLastDate,app,d-nd);AddTime(today,app,nd);}
  else AddTime(gLastDate,app,d);
 } else AddTime(gLastDate,app,d);}

static IAudioMeterInformation* gMeter;
static bool Audible(){
 if(!gMeter){
  IMMDeviceEnumerator*e=0;
  if(FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),0,CLSCTX_ALL,__uuidof(IMMDeviceEnumerator),(void**)&e)))return false;
  IMMDevice*d=0;
  if(SUCCEEDED(e->GetDefaultAudioEndpoint(eRender,eConsole,&d))){
   d->Activate(__uuidof(IAudioMeterInformation),CLSCTX_ALL,0,(void**)&gMeter);
   d->Release();}
  e->Release();}
 if(!gMeter)return false;
 float v=0;return SUCCEEDED(gMeter->GetPeakValue(&v))&&v>1e-4f;}
static bool Idle(){
 LASTINPUTINFO li={sizeof(li)};
 return GetLastInputInfo(&li)&&GetTickCount()-li.dwTime>60000;}

static void Tick(){
 u64 now=ActiveMs();SYSTEMTIME st;GetLocalTime(&st);W today=FmtDate(&st);int64_t wl=WallSec(st);
 if(!gLastTick){gLastTick=now;gLastDate=today;gLastWall=wl;return;}
 if(gLocked){gLastTick=now;gLastDate=today;gLastWall=wl;gApp.clear();return;}
 if(Idle()&&!Audible()){gLastTick=now;gLastDate=today;gLastWall=wl;gApp.clear();return;}
 W app=Foreground();
 if(today!=gLastDate){Commit(gApp,now,st,wl,today);gApp=app;gLastTick=now;gLastDate=today;gLastWall=wl;return;}
 if(app==gApp){
  if(!app.empty()){u64 s=(now>=gLastTick?now-gLastTick:0)/1000;if(s){AddTime(gLastDate,app,s);gLastTick+=s*1000;}}
  else gLastTick=now;
 } else {Commit(gApp,now,st,wl,today);gApp=app;gLastTick=now;}
 gLastWall=wl;}

static void Flush(){
 u64 now=ActiveMs();SYSTEMTIME st;GetLocalTime(&st);W today=FmtDate(&st);int64_t wl=WallSec(st);
 if(!gLocked&&!gApp.empty())Commit(gApp,now,st,wl,today);
 gLastTick=now;gLastDate=today;gLastWall=wl;}

static void Load(){
 gDays.clear();
 HANDLE h=CreateFileW(gData.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,0,OPEN_EXISTING,0,0);
 if(h==INVALID_HANDLE_VALUE)return;
 DWORD sz=GetFileSize(h,0);
 if(!sz||sz==INVALID_FILE_SIZE||sz>(32u<<20)){CloseHandle(h);return;}
 std::vector<char>b(sz+1,0);DWORD rd=0;BOOL ok=ReadFile(h,b.data(),sz,&rd,0);CloseHandle(h);
 if(!ok||!rd)return;
 int wl=MultiByteToWideChar(CP_UTF8,0,b.data(),(int)rd,0,0);if(wl<=0)return;
 W t(wl,L'\0');if(MultiByteToWideChar(CP_UTF8,0,b.data(),(int)rd,&t[0],wl)!=wl)return;
 size_t pos=0,cur=SIZE_MAX;
 while(pos<t.size()){
  size_t e=t.find(L'\n',pos);if(e==W::npos)e=t.size();
  W l=t.substr(pos,e-pos);pos=e+1;if(!l.empty()&&l.back()==L'\r')l.pop_back();
  while(!l.empty()&&(l[0]==L' '||l[0]==L'\t'))l.erase(0,1);
  if(l.empty())continue;
  size_t sp=l.rfind(L" \x2014 ");
  if(sp==W::npos){
   W d=l;
   if(d.size()>=8&&!d.compare(0,4,L"=== ")){size_t q=d.find(L" ===",4);if(q!=W::npos)d=d.substr(4,q-4);}
   if(d.size()==10&&d[4]==L'/'&&d[7]==L'/'){unsigned y,m,dy;
    if(swscanf_s(d.c_str(),L"%u/%u/%u",&y,&m,&dy)==3&&y>1900&&y<10000&&m&&m<13&&dy&&dy<32){
     SYSTEMTIME s={};s.wYear=y;s.wMonth=m;s.wDay=dy;d=FmtDate(&s);}}
   cur=SIZE_MAX;for(size_t i=0;i<gDays.size();++i)if(gDays[i].date==d){cur=i;break;}
   if(cur==SIZE_MAX){gDays.push_back({d,{}});cur=gDays.size()-1;}
   continue;}
  if(cur==SIZE_MAX)continue;
  W name=l.substr(0,sp),ts=l.substr(sp+3);
  if(!_wcsicmp(name.c_str(),L"TOTAL"))continue;
  unsigned hh,mm,ss;if(swscanf_s(ts.c_str(),L"%u:%u:%u",&hh,&mm,&ss)==3)
   gDays[cur].apps[name]+=(u64)hh*3600+mm*60+ss;}}

static void Save(){
 if(!gDirty||gDays.empty())return;
 W out;bool first=true;
 for(auto&d:gDays){
  if(d.apps.empty())continue;
  if(!first)out+=L"\r\n";first=false;
  std::vector<std::pair<W,u64>>v(d.apps.begin(),d.apps.end());
  std::sort(v.begin(),v.end(),[](auto&a,auto&b){return a.second>b.second;});
  u64 tot=0;for(auto&p:v)tot+=p.second;
  out+=d.date+L"\r\nTOTAL \x2014 "+Fmt(tot)+L"\r\n";
  for(auto&p:v)out+=p.first+L" \x2014 "+Fmt(p.second)+L"\r\n";}
 int len=WideCharToMultiByte(CP_UTF8,0,out.c_str(),(int)out.size(),0,0,0,0);if(len<=0)return;
 std::vector<char>b(len);WideCharToMultiByte(CP_UTF8,0,out.c_str(),(int)out.size(),b.data(),len,0,0);
 W tmp=gData+L".tmp";
 HANDLE h=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,0,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,0);
 if(h==INVALID_HANDLE_VALUE)return;
 DWORD wr=0;BOOL ok=WriteFile(h,b.data(),len,&wr,0);CloseHandle(h);
 if(!ok||(int)wr!=len){DeleteFileW(tmp.c_str());return;}
 if(MoveFileExW(tmp.c_str(),gData.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))gDirty=false;}

static bool AutoOn(){
 HKEY k;if(RegOpenKeyExW(HKEY_CURRENT_USER,RUNKEY,0,KEY_READ,&k))return false;
 wchar_t v[MAX_PATH*2]={};DWORD sz=sizeof(v),ty=0;LONG r=RegQueryValueExW(k,RUNVAL,0,&ty,(BYTE*)v,&sz);RegCloseKey(k);
 if(r||ty!=REG_SZ||sz<2)return false;
 W s=v;if(s.size()>=2&&s.front()==L'"'&&s.back()==L'"')s=s.substr(1,s.size()-2);
 return!_wcsicmp(s.c_str(),gExe.c_str());}
static void SetAuto(bool on){
 HKEY k;if(RegOpenKeyExW(HKEY_CURRENT_USER,RUNKEY,0,KEY_SET_VALUE,&k))return;
 if(on){W q=L"\""+gExe+L"\"";RegSetValueExW(k,RUNVAL,0,REG_SZ,(BYTE*)q.c_str(),(q.size()+1)*2);}
 else RegDeleteValueW(k,RUNVAL);
 RegCloseKey(k);}

static W BuildText(){
 W t=L"METEE\n\n"+Today()+L"\n\n";
 M apps;if(auto*p=TodayApps())apps=*p;
 if(!gApp.empty()&&gLastTick&&!gLocked){u64 d=(ActiveMs()-gLastTick)/1000;if(d)apps[gApp]+=d;}
 u64 tot=0;for(auto&kv:apps)tot+=kv.second;
 t+=L"TOTAL  "+Fmt(tot)+L"\n\nAPPLICATIONS\n\n";
 std::vector<std::pair<W,u64>>v(apps.begin(),apps.end());
 std::sort(v.begin(),v.end(),[](auto&a,auto&b){return a.second>b.second;});
 for(auto&p:v)t+=p.first+L" \x2014 "+Fmt(p.second)+L"\n";
 return t;}

static void Show(HWND h){
 if(!gShown){ShowWindow(h,SW_SHOW);gShown=true;SetTimer(h,2,1000,0);}
 InvalidateRect(h,0,TRUE);SetForegroundWindow(h);}
static void Menu(HWND h){
 HMENU m=CreatePopupMenu();
 AppendMenuW(m,MF_STRING,1,L"Open");
 AppendMenuW(m,MF_STRING|(AutoOn()?MF_CHECKED:0),2,L"Start with Windows");
 POINT p;GetCursorPos(&p);SetForegroundWindow(h);
 TrackPopupMenu(m,TPM_RIGHTBUTTON|TPM_BOTTOMALIGN,p.x,p.y,0,h,0);
 PostMessageW(h,WM_NULL,0,0);DestroyMenu(m);}

static void SessionChange(WPARAM wp){
 if(wp==WTS_SESSION_LOCK){Tick();gLocked=true;gApp.clear();Save();}
 else if(wp==WTS_SESSION_UNLOCK){
  gLocked=false;gLastTick=ActiveMs();gLastDate=Today();
  SYSTEMTIME s;GetLocalTime(&s);gLastWall=WallSec(s);
  gApp=Foreground();}}

static LRESULT CALLBACK Proc(HWND h,UINT m,WPARAM wp,LPARAM lp){
 switch(m){
 case WM_PAINT:{PAINTSTRUCT ps;HDC dc=BeginPaint(h,&ps);RECT r;GetClientRect(h,&r);
  FillRect(dc,&r,(HBRUSH)GetStockObject(WHITE_BRUSH));
  W t=BuildText();HFONT of=(HFONT)SelectObject(dc,gFont);
  SetBkMode(dc,TRANSPARENT);SetTextColor(dc,0);
  r.left+=20;r.top+=20;r.right-=20;r.bottom-=20;
  DrawTextW(dc,t.c_str(),(int)t.size(),&r,DT_LEFT|DT_TOP|DT_WORDBREAK|DT_NOPREFIX);
  SelectObject(dc,of);EndPaint(h,&ps);return 0;}
 case WM_CLOSE:ShowWindow(h,SW_HIDE);gShown=false;KillTimer(h,2);return 0;
 case WM_TIMER:
  if(wp==1){Tick();if(++gSaveCnt>=30){gSaveCnt=0;Save();}}
  else if(wp==2&&gShown)InvalidateRect(h,0,TRUE);
  return 0;
 case WM_APP+1:
  if(lp==WM_LBUTTONUP)Show(h);
  else if(lp==WM_RBUTTONUP)Menu(h);
  return 0;
 case WM_COMMAND:
  if(LOWORD(wp)==1)Show(h);
  else if(LOWORD(wp)==2)SetAuto(!AutoOn());
  return 0;
 case WM_WTSSESSION_CHANGE:SessionChange(wp);return 0;
 case WM_QUERYENDSESSION:Flush();Save();return TRUE;
 case WM_ENDSESSION:if(wp){Flush();Save();}return 0;
 case WM_DESTROY:{
  KillTimer(h,1);KillTimer(h,2);WTSUnRegisterSessionNotification(h);
  NOTIFYICONDATAW n={};n.cbSize=sizeof(n);n.hWnd=h;n.uID=1;Shell_NotifyIconW(NIM_DELETE,&n);
  if(gFont)DeleteObject(gFont);PostQuitMessage(0);return 0;}
 }
 return DefWindowProcW(h,m,wp,lp);}

int WINAPI wWinMain(HINSTANCE hi,HINSTANCE,LPWSTR,int){
 SetProcessDPIAware();
 HANDLE mx=CreateMutexW(0,TRUE,MUTEX);if(!mx)return 1;
 if(GetLastError()==ERROR_ALREADY_EXISTS){if(HWND e=FindWindowW(CLS,0))PostMessageW(e,WM_COMMAND,1,0);CloseHandle(mx);return 0;}
 wchar_t ep[MAX_PATH];DWORD n=GetModuleFileNameW(0,ep,MAX_PATH);
 if(!n||n>=MAX_PATH){CloseHandle(mx);return 1;}
 CoInitializeEx(0,COINIT_APARTMENTTHREADED);
 gExe=ep;gData=DataDir()+L"\\activity.txt";
 bool first=GetFileAttributesW(gData.c_str())==INVALID_FILE_ATTRIBUTES;
 Load();
 WNDCLASSW wc={};wc.lpfnWndProc=Proc;wc.hInstance=hi;wc.lpszClassName=CLS;
 wc.hCursor=LoadCursor(0,IDC_ARROW);wc.hbrBackground=(HBRUSH)GetStockObject(WHITE_BRUSH);
 RegisterClassW(&wc);
 HDC sc=GetDC(0);int dpi=GetDeviceCaps(sc,LOGPIXELSY);ReleaseDC(0,sc);
 gFont=CreateFontW(-MulDiv(10,dpi,72),0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,
  OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,FIXED_PITCH|FF_MODERN,L"Consolas");
 gWnd=CreateWindowExW(0,CLS,L"Metee",WS_OVERLAPPEDWINDOW&~(WS_MAXIMIZEBOX|WS_THICKFRAME),
  CW_USEDEFAULT,CW_USEDEFAULT,500,600,0,0,hi,0);
 if(!gWnd){CloseHandle(mx);return 1;}
 NOTIFYICONDATAW ni={};ni.cbSize=sizeof(ni);ni.hWnd=gWnd;ni.uID=1;
 ni.uFlags=NIF_ICON|NIF_MESSAGE|NIF_TIP;ni.uCallbackMessage=WM_APP+1;
 ni.hIcon=LoadIcon(0,IDI_APPLICATION);wcscpy_s(ni.szTip,L"Metee");
 Shell_NotifyIconW(NIM_ADD,&ni);
 WTSRegisterSessionNotification(gWnd,NOTIFY_FOR_THIS_SESSION);
 SetTimer(gWnd,1,1000,0);
 if(first&&!AutoOn())SetAuto(true);
 gLastTick=ActiveMs();gLastDate=Today();
 SYSTEMTIME it;GetLocalTime(&it);gLastWall=WallSec(it);
 gApp=Foreground();
 MSG msg;int r=0;
 while((r=GetMessageW(&msg,0,0,0))>0){TranslateMessage(&msg);DispatchMessageW(&msg);}
 Flush();Save();
 if(gMeter)gMeter->Release();
 CloseHandle(mx);CoUninitialize();
 return r==-1?1:0;}