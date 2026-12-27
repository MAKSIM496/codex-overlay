#include <share.h>
typedef long long I64;
typedef struct {char key[96];int calls;I64 cost;} Tool;
typedef struct {
 I64 all,input,cache,out,base,lastInput,lastCache,lastTime;
 int calls,baseCalls,n,pending;
 Tool tools[96];int percent,left;
} Stats;
typedef struct {
 WCHAR id[37],file[640],title[240];
 I64 offset;int recent;
} Session;
typedef struct {int index,used;I64 reset;char stamp[30];} Sample;
static WCHAR home[420];
static Session *sessions;
static int sessionCount,current=-1;
static Stats totals;
static Sample *samples;
static int sampleCount,capacity;
static I64 pos;
static char buf[16385];
static const char *after(const char *s,const char *pattern){
 const char *p=strstr(s,pattern);return p?p+strlen(pattern):NULL;
}
static I64 num(const char *s,const char *pattern){
 const char *v=after(s,pattern);return v?_strtoi64(v,NULL,10):0;
}
static void jsontext(const char *s,const char *key,WCHAR *dst,int cap){
 const char *p=after(s,key);if(!p)return;
 int n=0;
 while(*p&&*p!='"'&&n<cap-1){
  if(*p=='\\'&&p[1]){
   p++;if(*p=='u'&&strlen(p)>4){char h[5]={0};memcpy(h,p+1,4);dst[n++]=(WCHAR)strtoul(h,NULL,16);p+=5;}
   else{dst[n++]=strchr("nrt",*p)?' ':(WCHAR)*p;p++;}
  }else{
   const char *q=p;while(*p&&*p!='"'&&*p!='\\')p++;
   int len=(int)(p-q);if(len>cap-1-n)len=cap-1-n;
   n+=MultiByteToWideChar(CP_UTF8,0,q,len,dst+n,cap-1-n);
  }
 }
 dst[n]=0;
}
static void normalize(WCHAR *s){
 int n=0;
 for(int i=0;s[i];i++){
  if(s[i]<=32){if(n&&s[n-1]!=32)s[n++]=32;}
  else s[n++]=s[i];
 }
 while(n&&(s[n-1]==32||s[n-1]==0x2026))--n;s[n]=0;
}
static int findId(const WCHAR *id){
 for(int i=0;i<sessionCount;i++)if(!wcscmp(sessions[i].id,id))return i;
 return -1;
}
static void scan(const WCHAR *folder,int level){
 WCHAR mask[720];swprintf(mask,LEN(mask),L"%ls\\%ls",folder,level?L"*":L"rollout-*.jsonl");
 WIN32_FIND_DATAW data;HANDLE h=FindFirstFileW(mask,&data);if(h==INVALID_HANDLE_VALUE)return;
 FILETIME now;GetSystemTimeAsFileTime(&now);
 do{
  if(data.cFileName[0]=='.'||(data.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))continue;
  WCHAR path[640];if(wcslen(folder)+wcslen(data.cFileName)+2>=LEN(path))continue;
  swprintf(path,LEN(path),L"%ls\\%ls",folder,data.cFileName);
  if(level){if(data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)scan(path,level-1);continue;}
  size_t len=wcslen(data.cFileName);if(len<42)continue;
  WCHAR id[37]={0};wmemcpy(id,data.cFileName+len-42,36);
  int i=findId(id);
  if(i<0){
   if(sessionCount%32==0){void *p=realloc(sessions,(sessionCount+32)*sizeof(Session));if(!p)break;sessions=p;}
   i=sessionCount++;memset(&sessions[i],0,sizeof(Session));wcscpy(sessions[i].id,id);
  }
  wcscpy(sessions[i].file,path);
  ULARGE_INTEGER x,y;memcpy(&x,&now,8);memcpy(&y,&data.ftLastWriteTime,8);
  sessions[i].recent=y.QuadPart+180000000000ULL>=x.QuadPart;
 }while(FindNextFileW(h,&data));
 FindClose(h);
}
static int route;
static int dbrow(void *ctx,int n,char **v,char **keys){
 if(!v[0])return 0;
 WCHAR id[37]={0};
 if(ctx){
  const char *p=after(v[0],"/local/");if(!p||strlen(p)<36)return 0;
  MultiByteToWideChar(CP_UTF8,0,p,36,id,36);
  int i=findId(id);if(i>=0&&!wcscmp(sessions[i].title,(WCHAR*)ctx))route=route==-1||route==i?i:-2;
 }else if(n>1&&v[1]){
  MultiByteToWideChar(CP_UTF8,0,v[0],-1,id,37);
  int i=findId(id);
  if(i>=0&&!sessions[i].title[0]){MultiByteToWideChar(CP_UTF8,0,v[1],-1,sessions[i].title,240);normalize(sessions[i].title);}
 }
 return 0;
}
static void dbread(const WCHAR *name,const char *sql,WCHAR *title){
 static HMODULE lib;
 if(!lib)lib=LoadLibraryExW(L"winsqlite3.dll",NULL,LOAD_LIBRARY_SEARCH_SYSTEM32);
 if(!lib)return;
 int (*openDb)(const char*,void**,int,const char*)=(void*)GetProcAddress(lib,"sqlite3_open_v2");
 int (*run)(void*,const char*,int(*)(void*,int,char**,char**),void*,char**)=(void*)GetProcAddress(lib,"sqlite3_exec");
 int (*closeDb)(void*)=(void*)GetProcAddress(lib,"sqlite3_close");
 if(!openDb||!run||!closeDb)return;
 WCHAR path[512];char utf[2048];void *db=NULL;
 swprintf(path,LEN(path),L"%ls\\%ls",home,name);
 WideCharToMultiByte(CP_UTF8,0,path,-1,utf,sizeof(utf),NULL,NULL);
 if(openDb(utf,&db,1,NULL)==0)run(db,sql,dbrow,title,NULL);
 if(db)closeDb(db);
}
static int match(WCHAR *title){
 static ULONGLONG next;
 static FILETIME last;
 WCHAR path[512];swprintf(path,LEN(path),L"%ls\\session_index.jsonl",home);
 WIN32_FILE_ATTRIBUTE_DATA attr={0};GetFileAttributesExW(path,GetFileExInfoStandard,&attr);
 if(GetTickCount64()>=next||CompareFileTime(&last,&attr.ftLastWriteTime)){
  last=attr.ftLastWriteTime;next=GetTickCount64()+12000;
  WCHAR dir[512];swprintf(dir,LEN(dir),L"%ls\\sessions",home);scan(dir,3);
  FILE *fp=_wfsopen(path,L"rb",_SH_DENYNO);
  if(fp){
   while(fgets(buf,sizeof(buf),fp)){
    WCHAR id[37]={0};jsontext(buf,"\"id\":\"",id,37);
    int i=findId(id);if(i<0)continue;
    jsontext(buf,"\"thread_name\":\"",sessions[i].title,240);normalize(sessions[i].title);
   }
   fclose(fp);
  }
 }
 normalize(title);if(!title[0])return -1;
 for(int pass=0;pass<2;pass++){
  int found=-1;
  for(int i=0;i<sessionCount;i++){
   const WCHAR *t=sessions[i].title;size_t n=wcslen(t);
   if(!n)continue;
   if(!wcscmp(t,title)||(!wcsncmp(title,t,n)&&(!wcsncmp(title+n,L" - ",3)||!wcsncmp(title+n,L" — ",3)))||
      (wcslen(title)>=32&&!wcsncmp(t,title,wcslen(title)))){
     if(found>=0){route=-1;dbread(L".codex-global-state.sqlite","SELECT value FROM settings WHERE key='desktop-last-route-v1'",title);return route;}
     found=i;
   }
  }
  if(found>=0||pass)return found;
  static ULONGLONG nextdb;
  if(GetTickCount64()<nextdb)return -1;
  nextdb=GetTickCount64()+10000;
  dbread(L"state_5.sqlite","SELECT id,coalesce(nullif(name,''),substr(title,1,180)) FROM threads WHERE archived=0 AND agent_role IS NULL",NULL);
 }
 return -1;
}
static int tool(const char *name){
 for(int i=0;i<totals.n;i++)if(!strcmp(totals.tools[i].key,name))return i;
 if(totals.n>=95)return 94;
 int i=totals.n++;strncpy(totals.tools[i].key,name,95);return i;
}
static I64 eventtime(const char *s){
 const char *t=after(s,"\"timestamp\":\"");
 int year,month,day,hour,minute,second;
 if(!t||sscanf(t,"%d-%d-%dT%d:%d:%d",&year,&month,&day,&hour,&minute,&second)!=6)return 0;
 SYSTEMTIME utc={0};FILETIME ft;
 utc.wYear=year;utc.wMonth=month;utc.wDay=day;utc.wHour=hour;utc.wMinute=minute;utc.wSecond=second;
 if(!SystemTimeToFileTime(&utc,&ft))return 0;
 ULARGE_INTEGER x;memcpy(&x,&ft,8);return (I64)(x.QuadPart/10000000ULL)-11644473600LL;
}
static void event(const char *s){
 const char *p=after(s,"\"payload\":{\"type\":\"");if(!p||p-s>230)return;
 if(!strncmp(p,"task_started\"",13)){totals.base=totals.all;totals.baseCalls=totals.calls;totals.pending=0;return;}
 if(!strncmp(p,"token_count\"",12)){
  const char *u=after(p,"\"total_token_usage\":{");if(!u)return;
  I64 n=num(u,"\"total_tokens\":");if(!n)return;
  if(n>totals.all&&totals.pending){
   int i=totals.pending<0?tool("shared"):totals.pending-1;
   totals.tools[i].cost+=n-totals.all;totals.pending=0;
  }
  if(n!=totals.all){
   const char *last=after(p,"\"last_token_usage\":{");
   totals.lastTime=eventtime(s);
   totals.lastInput=last&&strstr(last,"\"cached_input_tokens\":")?num(last,"\"input_tokens\":"):0;
   totals.lastCache=last?num(last,"\"cached_input_tokens\":"):0;
  }
  totals.all=n;totals.cache=num(u,"\"cached_input_tokens\":");totals.input=num(u,"\"input_tokens\":");totals.out=num(u,"\"output_tokens\":");return;
 }
 if(!strstr(s,"\"response_item\""))return;
 char key[96]={0};size_t len=strcspn(p,"\"");if(len>=95)return;memcpy(key,p,len);
 if(strcmp(key,"function_call")&&strcmp(key,"custom_tool_call")&&strcmp(key,"web_search_call")&&strcmp(key,"image_generation_call")&&strcmp(key,"local_shell_call")&&strcmp(key,"tool_search_call"))return;
 const char *name=after(p,"\"name\":\"");
 if(name){len=strcspn(name,"\"");if(len&&len<95){memcpy(key,name,len);key[len]=0;}}
 if(!strcmp(key,"exec")){
  const char *q=p;int had=0;
  while((q=after(q,"tools."))){
   size_t n=strspn(q,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_");
   if(n==0||n>94||q[n]!='(')continue;
   if(had&&(n!=strlen(key)||memcmp(key,q,n))){strcpy(key,"shared");break;}
   memcpy(key,q,n);key[n]=0;had=1;
  }
 }
 int i=tool(key);totals.calls++;totals.tools[i].calls++;
 totals.pending=totals.pending&&totals.pending!=i+1?-1:i+1;
}
static void sample(const char *s,int i){
 const char *p=after(s,"\"limit_id\":\"codex\"");if(!p)return;
 p=after(p,"\"primary\":{");if(!p||num(p,"\"window_minutes\":")!=300)return;
 I64 reset=num(p,"\"resets_at\":");if(reset<=time(NULL))return;
 const char *stamp=after(s,"\"timestamp\":\"");if(!stamp||strlen(stamp)<20)return;
 if(sampleCount==capacity){void *m=realloc(samples,(capacity+256)*sizeof(Sample));if(!m)return;samples=m;capacity+=256;}
 Sample *x=&samples[sampleCount++];x->index=i;x->reset=reset;x->used=(int)num(p,"\"used_percent\":");
 size_t len=strcspn(stamp,"\"");if(len>29)len=29;memcpy(x->stamp,stamp,len);x->stamp[len]=0;
}
static int readlog(int i,int limits){
 I64 *offset=limits?&sessions[i].offset:&pos;
 FILE *f=_wfsopen(sessions[i].file,L"rb",_SH_DENYNO);if(!f)return 0;
 _fseeki64(f,0,SEEK_END);I64 end=_ftelli64(f);
 if(end<*offset){*offset=0;if(!limits)memset(&totals,0,sizeof totals);}
 if(end>*offset){
  _fseeki64(f,end-1,SEEK_SET);if(fgetc(f)!=10){fclose(f);return 1;}
  _fseeki64(f,*offset,SEEK_SET);
  int skip=0;
  while(*offset<end&&fgets(buf,(int)min((I64)sizeof(buf),end-*offset+1),f)){
   size_t n=strlen(buf);if(!n)break;
   *offset+=n;
   if(!skip){if(limits){if(strstr(buf,"\"type\":\"token_count\""))sample(buf,i);}else event(buf);}
   skip=buf[n-1]!=10;
  }
 }
 fclose(f);return 1;
}
static int order(const void *a,const void *b){return strcmp(((Sample*)a)->stamp,((Sample*)b)->stamp);}
static int stats(int i){
 static ULONGLONG next;
 if(i<0)return 0;
 if(current!=i){memset(&totals,0,sizeof totals);current=i;pos=0;next=0;}
 if(!readlog(i,0)||!totals.all)return 0;
 if(GetTickCount64()>=next){
  next=GetTickCount64()+5000;
  for(int k=0;k<sessionCount;k++)if(sessions[k].recent||k==i)readlog(k,1);
  I64 now=time(NULL);int n=0;
  for(int k=0;k<sampleCount;k++)if(samples[k].reset>now)samples[n++]=samples[k];
  sampleCount=n;totals.left=totals.percent=-1;
  if(n){
   qsort(samples,n,sizeof(Sample),order);
   Sample last=samples[n-1];totals.left=100-last.used;
   int high=-1,part=0,seen=0;
   for(int k=0;k<n;k++){
    Sample v=samples[k];if(llabs(v.reset-last.reset)>15)continue;
    if(v.index==i)seen=1;
    if(v.used>high){if(high>=0&&v.index==i)part+=v.used-high;high=v.used;}
   }
   if(seen&&n>=2)totals.percent=part;
  }
 }
 return 1;
}

