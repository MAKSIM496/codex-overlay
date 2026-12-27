#include "access.h"
#include "stats.h"
#include <math.h>
static DWORD owner;
static HWND line,tip;
static HANDLE parent;
static SRWLOCK lock=SRWLOCK_INIT;
typedef struct {Anchor a; Stats data; ULONGLONG updated;} Frame;
static Frame frame,view;
static UINT trayMsg;
static NOTIFYICONDATAW tray;
static void initHome(void){
 if(!GetEnvironmentVariableW(L"CODEX_HOME",home,390)){GetEnvironmentVariableW(L"USERPROFILE",home,390);wcscat(home,L"\\.codex");}
}
static DWORD WINAPI monitor(void *arg){
 initHome();if(!init_access())return 1;
 for(;;){
  HWND h=GetForegroundWindow();DWORD pid=0;GetWindowThreadProcessId(h,&pid);
  if(pid==owner&&h&&!IsIconic(h)){
   Anchor a={0};
   if(inspect(h,&a)){
    int index=match(a.title);
    int ok=stats(index);
    AcquireSRWLockExclusive(&lock);
    if(ok){frame.a=a;frame.data=totals;frame.updated=GetTickCount64();}
    else frame.updated=0;
    ReleaseSRWLockExclusive(&lock);
   }
  }
  Sleep(1000);
 }
}
typedef struct {HDC dc;HBITMAP bmp,old;DWORD *bits;int w,h;} Surface;
static Surface bar,card;
static void release(Surface *s){
 if(s->dc){SelectObject(s->dc,s->old);DeleteObject(s->bmp);DeleteDC(s->dc);memset(s,0,sizeof *s);}
}
static int make(Surface *s,int w,int h){
 release(s);if(w<=0||h<=0||w>8192||h>4096)return 0;
 BITMAPINFO b={0};b.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);b.bmiHeader.biWidth=w;b.bmiHeader.biHeight=-h;
 b.bmiHeader.biPlanes=1;b.bmiHeader.biBitCount=32;
 s->dc=CreateCompatibleDC(NULL);s->bmp=CreateDIBSection(s->dc,&b,DIB_RGB_COLORS,(void**)&s->bits,NULL,0);
 if(!s->bmp){release(s);return 0;}
 s->old=SelectObject(s->dc,s->bmp);s->w=w;s->h=h;SetBkMode(s->dc,TRANSPARENT);return 1;
}
static void draw(HWND w,Surface *s,int x,int y,int opacity){
 if(!s->dc)return;
 POINT p={x,y},o={0};SIZE z={s->w,s->h};BLENDFUNCTION blend={AC_SRC_OVER,0,(BYTE)opacity,AC_SRC_ALPHA};
 if(UpdateLayeredWindow(w,NULL,&p,&z,s->dc,&o,0,&blend,ULW_ALPHA))SetWindowPos(w,HWND_TOPMOST,x,y,0,0,SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW);
}
static HFONT font(int size,int bold){
 return CreateFontW(-size,0,0,0,bold?600:400,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
}
static int gray(DWORD c){return (GetRValue(c)*3+GetGValue(c)*10+GetBValue(c)*3+8)>>4;}
static void paintBar(const WCHAR *str,int w,int h,int dpi,int light){
 if(!make(&bar,w,h))return;
 HDC dc=bar.dc;RECT r={0,0,w,h};SetTextColor(dc,RGB(255,255,255));
 int size=min(h-2,MulDiv(12,dpi,96));SIZE z;
 for(;;){
  HFONT f=font(size,0);HGDIOBJ old=SelectObject(dc,f);
  GetTextExtentPoint32W(dc,str,lstrlenW(str),&z);
  int fits=z.cx<w-2||size<=10;
  if(fits)DrawTextW(dc,str,-1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);
  SelectObject(dc,old);DeleteObject(f);if(fits)break;size--;
 }
 GdiFlush();
 for(int i=0;i<w*h;i++){DWORD a=gray(bar.bits[i]);bar.bits[i]=(a<<24)|(a*(light?105:178)/255)*0x10101;}
}
static const WCHAR *number(I64 n){
 static WCHAR store[12][40];static int j;WCHAR *s=store[(j++)%12];WCHAR raw[32];
 swprintf(raw,LEN(raw),L"%lld",n);int len=lstrlenW(raw),k=0;
 for(int i=0;i<len;i++){if(i&&(len-i)%3==0)s[k++]=0xa0;s[k++]=raw[i];}s[k]=0;return s;
}
static const WCHAR *toolname(const char *k){
 static WCHAR name[120];
 const char *keys[]={"exec_command","write_stdin","apply_patch","web__run","web_search_call","skills__read","view_image","wait","js","exec","shared","mcp__codex_app__open_in_codex"};
 const WCHAR *names[]={L"Команды терминала",L"Ввод и ожидание команд",L"Правки файлов",L"Веб-поиск",L"Веб-поиск",L"Чтение навыков",L"Просмотр изображений",L"Ожидание",L"JavaScript",L"Выполнение кода",L"Совместные шаги",L"Открытие в Codex"};
 for(int i=0;i<LEN(keys);i++)if(!strcmp(k,keys[i]))return names[i];
 MultiByteToWideChar(CP_UTF8,0,k,-1,name,LEN(name));return name;
}
static int rankTool(const void *p,const void *q){
 const Tool *a=p,*b=q;return a->cost==b->cost?strcmp(a->key,b->key):(a->cost>b->cost?-1:1);
}
static int scale,fg,muted;
#define PX(x) MulDiv((x),scale,96)
static HFONT fonts[3];
static void cell(int x,int y,int w,int h,const WCHAR *s,int style,int color,int flags){
 RECT r={PX(x),PX(y),PX(x+w),PX(y+h)};
 SelectObject(card.dc,fonts[style]);SetTextColor(card.dc,color*0x10101);
 DrawTextW(card.dc,s,-1,&r,DT_NOPREFIX|flags);
}
static void cacheText(const Stats *d,I64 now,WCHAR *rate,WCHAR *age){
 if(d->lastInput>0&&d->lastCache<=d->lastInput){
  int pct=(int)((d->lastCache*1000+d->lastInput/2)/d->lastInput);
  if(pct==1000&&d->lastCache<d->lastInput)pct=999;
  if(!pct&&d->lastCache)wcscpy(rate,L"<0,1%");
  else if(pct%10)wsprintfW(rate,L"%d,%d%%",pct/10,pct%10);
  else wsprintfW(rate,L"%d%%",pct/10);
 }else wcscpy(rate,L"—");
 I64 sec=now-d->lastTime;
 if(!d->lastTime||sec<0)wcscpy(age,L"—");
 else if(sec<3600)wsprintfW(age,L"%02d:%02d",(int)(sec/60),(int)(sec%60));
 else if(sec<86400)wsprintfW(age,L"%d ч %02d м",(int)(sec/3600),(int)(sec/60%60));
 else wsprintfW(age,L"%d д",(int)(sec/86400));
}
static void paintCard(int dpi,int room,int light,Stats *d){
 int n=min(13,d->n)+(d->n>13),count=12+(n?n+1:0);
 int height=87+21*count+(n?63:0);
 scale=min(dpi,max(52,(room-12)*96/height));
 if(!make(&card,PX(352),PX(height)))return;
 fg=light?32:245;muted=light?76:205;int bg=light?255:45,rule=light?220:71;
 int w=card.w,h=card.h;
 RECT area={0,0,w,h};
 HBRUSH brush=CreateSolidBrush(bg*0x10101);FillRect(card.dc,&area,brush);DeleteObject(brush);
 fonts[0]=font(MulDiv(125,scale,960),0);fonts[1]=font(MulDiv(135,scale,960),1);fonts[2]=font(MulDiv(115,scale,960),0);
 HGDIOBJ old=SelectObject(card.dc,fonts[0]);
 WCHAR part[36]=L"Нет данных",left[36]=L"Нет данных",cached[36];
 if(d->percent>0)wsprintfW(part,L"≈ %d%%",d->percent);else if(!d->percent)wcscpy(part,L"Нет прироста");
 if(d->left>=0)wsprintfW(left,L"%d%%",d->left);
 int pct=d->input?(int)((d->cache*1000+d->input/2)/d->input):0;
 wsprintfW(cached,L"%d,%d%%",pct/10,pct%10);
 WCHAR rate[24],age[32];cacheText(d,time(NULL),rate,age);
 const WCHAR *labels[]={L"Чат · оценка от лимита на 5 ч",L"Остаток по журналу",L"Токены за весь чат",L"Вход без кеша",L"Вход из кеша",L"Ответы модели",L"Кеш за весь чат",L"Кеш последнего шага",L"Из кеша на этом шаге",L"Токены за последний запрос",L"Вызовы за этот запрос",L"Вызовы за весь чат"};
 const WCHAR *values[]={part,left,number(d->all),number(d->input-d->cache),number(d->cache),number(d->out),cached,rate,d->lastInput?number(d->lastCache):L"—",number(d->all-d->base),number(d->calls-d->baseCalls),number(d->calls)};
 int y=11;
 for(int j=0;j<count;j++){
  int title=j==0||j==2||j==9||j==11;
  if(title&&j){RECT r={PX(16),PX(y+8),PX(336),PX(y+8)+1};HBRUSH b=CreateSolidBrush(rule*0x10101);FillRect(card.dc,&r,b);DeleteObject(b);y+=17;}
  int ht=title?24:21;const WCHAR *key,*val,*calls=NULL;
  if(j<12){key=labels[j];val=values[j];}
  else if(j==12){key=L"Инструмент";calls=L"Вызовы";val=L"Токены шагов";}
  else{
   int k=j-13;Tool t=d->tools[k];key=toolname(t.key);
   if(k==13){key=L"Остальные";for(int u=14;u<d->n;u++){t.calls+=d->tools[u].calls;t.cost+=d->tools[u].cost;}}
   val=t.cost?number(t.cost):L"—";calls=t.calls?number(t.calls):L"—";
  }
  int flags=DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS;
  cell(16,y,calls?159:217,ht,key,title,title?fg:muted,flags);
  if(calls)cell(175,y,54,ht,calls,0,muted,flags|DT_RIGHT);
  cell(232,y,104,ht,val,title,j==12?muted:fg,flags|DT_RIGHT);y+=ht;
 }
 if(n)cell(16,y+9,320,54,L"Таймер идёт с последнего шага. Срок кеша неизвестен. Доля лимита приблизительная. Токены шагов включают контекст.",2,muted,DT_WORDBREAK);
 SelectObject(card.dc,old);for(int i=0;i<3;i++)DeleteObject(fonts[i]);GdiFlush();
 int rad=PX(14);
 for(int j=0;j<h;j++)for(int i=0;i<w;i++){
  int x=min(i,w-1-i),y0=min(j,h-1-j),v=gray(card.bits[j*w+i]),a=255;
  if(x==0||y0==0)v=rule;
  if(x<rad&&y0<rad){
   double dx=rad-x-.5,dy=rad-y0-.5,dist=sqrt(dx*dx+dy*dy);
   if(dist>rad-1)v=rule;
   if(dist>rad-.5)a=(int)max(0.,(rad+.5-dist)*255.);
  }
  card.bits[j*w+i]=((DWORD)a<<24)|((v*a/255)*0x10101);
 }
}
static int blocked(RECT *r){
 const WCHAR *names[]={L"Shell_TrayWnd",L"Shell_SecondaryTrayWnd"};
 for(int i=0;i<2;i++){
  HWND w=NULL;RECT barbox,inter;
  while((w=FindWindowExW(NULL,w,names[i],NULL)))if(IsWindowVisible(w)&&GetWindowRect(w,&barbox)&&IntersectRect(&inter,&barbox,r))return 1;
 }
 return 0;
}
static ULONGLONG hover,lastTick;
static double progress;
static void hideCard(void){
 if(card.dc){ShowWindow(tip,SW_HIDE);release(&card);}
 hover=0;progress=0;
}
static void tick(void){
 static RECT previous;static int lastDpi,lastLight;
 static WCHAR prior[160];static Stats shown;
 ULONGLONG now=GetTickCount64();
 AcquireSRWLockShared(&lock);view=frame;ReleaseSRWLockShared(&lock);
 Anchor *a=&view.a;Stats *d=&view.data;RECT b,r=a->area;
 if(!view.updated||now-view.updated>5000||GetForegroundWindow()!=a->hwnd||IsIconic(a->hwnd)||!GetWindowRect(a->hwnd,&b)||b.right-b.left!=a->box.right-a->box.left||b.bottom-b.top!=a->box.bottom-a->box.top)goto hide;
 OffsetRect(&r,b.left-a->box.left,b.top-a->box.top);if(blocked(&r))goto hide;
 int dpi=GetDpiForWindow(a->hwnd),w=r.right-r.left,h=r.bottom-r.top;
 static I64 second,source;static int lastWidth;
 static WCHAR label[160];
 I64 nowSec=time(NULL);
 if(second!=nowSec||source!=d->all||lastWidth!=w||lastTick==0){
  second=nowSec;source=d->all;lastWidth=w;
  WCHAR rate[24],age[32];cacheText(d,nowSec,rate,age);
  if(w<235)wsprintfW(label,L"Кеш %s  ·  %s",rate,age);
  else wsprintfW(label,w<360?L"Выз. %d  ·  %s ток.  ·  Кеш %s  ·  %s":L"Вызовы %d   ·   Токены %s   ·   Кеш %s   ·   %s",d->calls,number(d->all),rate,age);
 }
 int moved=!EqualRect(&r,&previous)||dpi!=lastDpi||a->light!=lastLight;
 if(!IsWindowVisible(line)||moved||wcscmp(label,prior)){
  paintBar(label,w,h,dpi,a->light);draw(line,&bar,r.left,r.top,255);
  previous=r;lastDpi=dpi;lastLight=a->light;wcscpy(prior,label);
 }
 POINT p;RECT hot=r;InflateRect(&hot,0,3);
 int over=GetCursorPos(&p)&&PtInRect(&hot,p);
 if(over&&!hover)hover=now;if(!over)hover=0;
 double delta=min((double)(now-lastTick),40.);lastTick=now;
 if(over&&(progress>0||now-hover>=180))progress=min(1.,progress+delta/160.);
 else if(!over)progress=max(0.,progress-delta/110.);
 if(progress<=0){if(card.dc)hideCard();return;}
 int dirty=!card.dc||moved||memcmp(&shown,d,sizeof(Stats));
 MONITORINFO mi={sizeof mi};GetMonitorInfoW(MonitorFromWindow(a->hwnd,MONITOR_DEFAULTTONEAREST),&mi);
 if(dirty){shown=*d;qsort(d->tools,d->n,sizeof(Tool),rankTool);paintCard(dpi,r.top-mi.rcWork.top,a->light,d);}
 double alpha=1.-(1.-progress)*(1.-progress);
 int x=max(mi.rcWork.left+4,min(mi.rcWork.right-card.w-4,r.left+(w-card.w)/2));
 int y=max(mi.rcWork.top+4,r.top-card.h-MulDiv(8,dpi,96)+(int)(7*(1.-alpha)));
 static int oldAlpha;
 if(dirty||oldAlpha!=(int)(alpha*255)){oldAlpha=(int)(alpha*255);draw(tip,&card,x,y,oldAlpha);}
 return;
hide:
 if(IsWindowVisible(line))ShowWindow(line,SW_HIDE);hideCard();
}
static void details(HWND w){
 WCHAR text[16000];Stats d=view.data;
 if(!d.all){MessageBoxW(w,L"Нет данных для открытого чата.",L"Codex",MB_OK);return;}
 int n=swprintf(text,LEN(text),L"Токены  %ls\nВход без кеша  %ls\nИз кеша  %ls\nВыход  %ls\nВызовы  %d\n\nИнструмент · вызовы · токены шагов\n",number(d.all),number(d.input-d.cache),number(d.cache),number(d.out),d.calls);
 qsort(d.tools,d.n,sizeof(Tool),rankTool);
 for(int i=0;i<d.n&&n>0&&n<15500;i++){
  Tool *t=d.tools+i;WCHAR raw[100]={0};MultiByteToWideChar(CP_UTF8,0,t->key,-1,raw,100);
  n+=swprintf(text+n,LEN(text)-n,L"%ls    %d    %ls\n",raw,t->calls,number(t->cost));
 }
 wcscat(text,L"\nТокены за шаг включают контекст модели. Общие шаги учтены один раз.");
 MessageBoxW(NULL,text,L"Codex · Статистика",MB_OK|MB_TOPMOST);
}
static LRESULT CALLBACK proc(HWND h,UINT msg,WPARAM wp,LPARAM lp){
 if(msg==WM_TIMER){
  static int fast;
  if(WaitForSingleObject(parent,0)==WAIT_OBJECT_0){PostQuitMessage(0);return 0;}
  tick();int anim=progress>0&&progress<1;
  if(fast!=anim){fast=anim;SetTimer(h,1,fast?16:90,NULL);}return 0;
 }
 if(msg==WM_APP+2&&(lp==WM_RBUTTONUP||lp==WM_CONTEXTMENU)){
  HMENU m=CreatePopupMenu();AppendMenuW(m,MF_STRING,1,L"Расход и инструменты");AppendMenuW(m,MF_STRING,2,L"Закрыть счётчик");
  POINT p;GetCursorPos(&p);SetForegroundWindow(h);
  int id=TrackPopupMenu(m,TPM_RETURNCMD|TPM_RIGHTBUTTON,p.x,p.y,0,h,NULL);DestroyMenu(m);
  if(id==1)details(h);if(id==2)PostQuitMessage(0);return 0;
 }
 if(msg==trayMsg&&trayMsg){Shell_NotifyIconW(NIM_ADD,&tray);return 0;}
 if(msg==WM_CLOSE){PostQuitMessage(0);return 0;}
 if(msg==WM_NCHITTEST)return HTTRANSPARENT;
 return DefWindowProcW(h,msg,wp,lp);
}
static BOOL CALLBACK findOwner(HWND h,LPARAM arg){
 if(!IsWindowVisible(h)||GetWindow(h,GW_OWNER))return TRUE; RECT rect;if(!GetWindowRect(h,&rect)||rect.right-rect.left<260||rect.bottom-rect.top<180)return TRUE;
 DWORD pid;GetWindowThreadProcessId(h,&pid);
 HANDLE p=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);if(!p)return TRUE;
 WCHAR path[512];DWORD n=512;
 if(QueryFullProcessImageNameW(p,0,path,&n)&&wcsstr(path,L"\\OpenAI.Codex_")&&wcsstr(path,L"\\app\\ChatGPT.exe"))owner=pid;
 CloseHandle(p);return !owner;
}
int WINAPI WinMain(HINSTANCE app,HINSTANCE prev,LPSTR args,int show){
 SetProcessDpiAwarenessContext((HANDLE)-4);
 HANDLE mutex=CreateMutexW(NULL,FALSE,L"Local\\CodexTinyMeterV1");
 if(!mutex||GetLastError()==ERROR_ALREADY_EXISTS)return 0;
 if(sscanf(args,"--codex %lu",&owner)!=1){for(int retry=0;retry<120&&!owner;retry++){EnumWindows(findOwner,0);if(!owner)Sleep(250);}}
 if(!owner)return 1;
 parent=OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,owner);
 WCHAR path[512];DWORD len=512;
 if(!parent||!QueryFullProcessImageNameW(parent,0,path,&len)||!wcsstr(path,L"\\OpenAI.Codex_")||!wcsstr(path,L"\\app\\ChatGPT.exe"))return 1;
 WNDCLASSW cls={0};cls.hInstance=app;cls.lpszClassName=L"CodexLocalMeter";cls.lpfnWndProc=proc;RegisterClassW(&cls);
 DWORD style=WS_EX_TOPMOST|WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE;
 line=CreateWindowExW(style,cls.lpszClassName,L"Meter",WS_POPUP,0,0,1,1,NULL,NULL,app,NULL);
 tip=CreateWindowExW(style,cls.lpszClassName,L"Tool usage",WS_POPUP,0,0,1,1,NULL,NULL,app,NULL);
 HWND control=CreateWindowExW(WS_EX_TOOLWINDOW,cls.lpszClassName,L"CodexOverlay",WS_POPUP,0,0,0,0,NULL,NULL,app,NULL);
 if(!control||!line||!tip)return 2;
 trayMsg=RegisterWindowMessageW(L"TaskbarCreated");
 tray.cbSize=sizeof tray;tray.hWnd=control;tray.uID=1;tray.uFlags=NIF_ICON|NIF_TIP|NIF_MESSAGE;tray.uCallbackMessage=WM_APP+2;
 tray.hIcon=LoadIconW(NULL,IDI_APPLICATION);wcscpy(tray.szTip,L"Codex · Счётчик токенов");
 Shell_NotifyIconW(NIM_ADD,&tray);
 HANDLE thread=CreateThread(NULL,0,monitor,NULL,0,NULL);if(thread)CloseHandle(thread);
 SetTimer(control,1,90,NULL);
 MSG msg;while(GetMessageW(&msg,NULL,0,0)>0){TranslateMessage(&msg);DispatchMessageW(&msg);}
 Shell_NotifyIconW(NIM_DELETE,&tray);release(&bar);release(&card);return 0;
}

