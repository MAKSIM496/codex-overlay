#define UNICODE
#define _UNICODE
#define COBJMACROS
#define INITGUID

#include <windows.h>
#include <uiautomation.h>
#include <shellapi.h>
#include <stdio.h>
#include <wchar.h>
#include <stdint.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#define LEN(a) (sizeof(a)/sizeof((a)[0]))
#define DROP(a) do{if(a){(a)->lpVtbl->Release(a);a=NULL;}}while(0)
typedef struct {HWND hwnd;RECT box,area;WCHAR title[512];int light;} Anchor;
static IUIAutomation *ui;
static IUIAutomationCondition *edits,*buttons;
static IUIAutomationTreeWalker *walker;
static int init_access(void){
    if(FAILED(CoInitializeEx(NULL,COINIT_MULTITHREADED)))return 0;
    if(FAILED(CoCreateInstance(&CLSID_CUIAutomation,NULL,CLSCTX_INPROC_SERVER,&IID_IUIAutomation,(void**)&ui)))return 0;
    VARIANT v={0};v.vt=VT_I4;v.lVal=UIA_EditControlTypeId;
    ui->lpVtbl->CreatePropertyCondition(ui,UIA_ControlTypePropertyId,v,&edits);
    v.lVal=UIA_ButtonControlTypeId;
    IUIAutomationCondition *b=NULL,*i=NULL;
    ui->lpVtbl->CreatePropertyCondition(ui,UIA_ControlTypePropertyId,v,&b);
    v.lVal=UIA_ImageControlTypeId;
    ui->lpVtbl->CreatePropertyCondition(ui,UIA_ControlTypePropertyId,v,&i);
    if(b&&i)ui->lpVtbl->CreateOrCondition(ui,b,i,&buttons);
    DROP(b);DROP(i);
    ui->lpVtbl->get_ControlViewWalker(ui,&walker);
    return edits&&buttons&&walker;
}
static int byx(const void *a,const void *b){return ((RECT*)a)->left-((RECT*)b)->left;}
static int inspect(HWND h,Anchor *out){
    IUIAutomationElement *root=NULL,*item=NULL,*parent=NULL;
    IUIAutomationElementArray *list=NULL;
    int count=0,n=0,ok=0;RECT bounds={0},row={0},rects[100];
    out->hwnd=h;GetWindowRect(h,&out->box);
    ui->lpVtbl->ElementFromHandle(ui,h,&root);if(!root)goto done;
    root->lpVtbl->FindAll(root,TreeScope_Descendants,edits,&list);if(!list)goto done;
    list->lpVtbl->get_Length(list,&count);
    for(int k=0;k<count;k++){
        list->lpVtbl->GetElement(list,k,&item);if(!item)continue;
        BSTR cls=NULL;BOOL off=TRUE;
        item->lpVtbl->get_CurrentClassName(item,&cls);item->lpVtbl->get_CurrentIsOffscreen(item,&off);
        if(cls&&!off&&wcsstr(cls,L"ProseMirror"))walker->lpVtbl->GetParentElement(walker,item,&parent);
        SysFreeString(cls);DROP(item);if(parent)break;
    }
    DROP(list);if(!parent)goto done;
    parent->lpVtbl->get_CurrentBoundingRectangle(parent,&bounds);
    parent->lpVtbl->FindAll(parent,TreeScope_Descendants,buttons,&list);if(!list)goto done;
    list->lpVtbl->get_Length(list,&count);
    for(int k=0;k<count&&n<100;k++){
        list->lpVtbl->GetElement(list,k,&item);if(!item)continue;
        RECT z={0};CONTROLTYPEID type=0;
        item->lpVtbl->get_CurrentBoundingRectangle(item,&z);
        item->lpVtbl->get_CurrentControlType(item,&type);DROP(item);
        if(IsRectEmpty(&z)||z.bottom>bounds.bottom+2)continue;
        rects[n++]=z;
        if(type==UIA_ButtonControlTypeId&&(IsRectEmpty(&row)||z.bottom>row.bottom||(z.bottom==row.bottom&&z.right>row.right)))row=z;
    }
    if(n<2||IsRectEmpty(&row))goto done;
    qsort(rects,n,sizeof(RECT),byx);
    int y=(row.top+row.bottom+1)/2,best=0,left=0,start=bounds.left;
    for(int k=0;k<n;k++){
        RECT z=rects[k];if(z.top>=y+9||z.bottom<=y-9)continue;
        if(start>bounds.left&&z.left-start>best){best=z.left-start;left=start;}
        if(z.right>start)start=z.right;
    }
    if(best<130)goto done;
    SetRect(&out->area,left+9,y-10,left+best-9,y+10);
    for(int k=0;k<22&&parent;k++){
        CONTROLTYPEID type=0;parent->lpVtbl->get_CurrentControlType(parent,&type);
        if(type==UIA_DocumentControlTypeId){
            BSTR name=NULL;parent->lpVtbl->get_CurrentName(parent,&name);
            if(name){lstrcpynW(out->title,name,LEN(out->title));SysFreeString(name);}
            ok=out->title[0]!=0;break;
        }
        walker->lpVtbl->GetParentElement(walker,parent,&item);DROP(parent);parent=item;item=NULL;
    }
    if(ok){
        HDC dc=GetDC(NULL);COLORREF c=GetPixel(dc,out->area.left+4,y-8);ReleaseDC(NULL,dc);
        out->light=GetRValue(c)+GetGValue(c)+GetBValue(c)>410;
    }
done:
    DROP(item);DROP(parent);DROP(list);DROP(root);return ok;
}

