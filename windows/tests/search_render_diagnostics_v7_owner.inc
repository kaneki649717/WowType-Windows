// Exact production owner-selection statements, surrounded ONLY by controlled
// view/focus/current boundaries. Inputs and HWNDs belong to this fixture.
namespace ownerfixture {
struct Request {};
struct View {
    HRESULT hr = S_OK; HWND out = nullptr;
    HRESULT GetWnd(HWND* result) { *result=out;fixture::current->add(fixture::ViewWnd,static_cast<uint32_t>(hr),out?1u:0u);fixture::finishApi();return hr; }
};
struct Result { View* view = nullptr; HWND owner = nullptr; };
struct Shell {
    View view;Result result;Request req;Request* request=&req;
    bool alive=true;
    bool popupCurrent(const Request&) { fixture::current->add(fixture::Current,alive?1u:0u);fixture::finishApi();return alive; }
};
HWND focusValue=nullptr;
HWND focus(){fixture::current->add(fixture::Focus,focusValue?1u:0u);fixture::finishApi();return focusValue;}
HWND root(HWND window,UINT flags){const HWND value=::GetAncestor(window,flags);fixture::current->add(fixture::Root,value?1u:0u);fixture::finishApi();return value;}
}
#define GetFocus ownerfixture::focus
#define GetAncestor ownerfixture::root
namespace baseline {
class OwnerSelection:public ownerfixture::Shell { public:void run(){
#include "../../build/search-render-diagnostics/baseline-owner.inc"
}};
}
namespace instrumented {
class OwnerSelection:public ownerfixture::Shell { public:void run(){
#include "../../build/search-render-diagnostics/instrumented-owner.inc"
}};
}
#undef GetFocus
#undef GetAncestor
namespace fixture {
struct OwnerSnapshot {
    std::vector<Call> calls;bool owner=false;DWORD error=0;
    bool operator==(const OwnerSnapshot& o)const{return calls==o.calls&&owner==o.owner&&error==o.error;}
};
template<class T>OwnerSnapshot ownerExecute(unsigned variant,HWND own){
    Trace trace;current=&trace;T selection;
    selection.result.view=variant==0?nullptr:&selection.view;
    selection.view.out=(variant==2||variant==5)?nullptr:own;
    selection.view.hr=variant==2||variant==3?E_ACCESSDENIED:S_OK;
    selection.alive=variant!=4;
    ownerfixture::focusValue=variant==5?nullptr:own;
    SetLastError(kSentinel);selection.run();
    OwnerSnapshot result{trace.calls,selection.result.owner!=nullptr,GetLastError()};
    if(variant==1)check(trace.count(Focus)==0,"VIEW_OWNER_DOES_NOT_ADD_GETFOCUS_QUERY");
    if(variant==3)check(trace.count(ViewWnd)==1&&trace.count(Focus)==1,"FAILED_GETWND_NONNULL_OUTPARAM_STILL_EXECUTES_ORIGINAL_FALLBACK");
    if(variant==4)check(trace.count(Root)==0,"STALE_POPUP_STOPS_BEFORE_ORIGINAL_ROOT_CALL");
    current=nullptr;return result;
}
void ownerCases(){
    HWND own=createOwn();check(own!=nullptr,"OWNER_FIXTURE_SELF_OWNED_HWND");
    std::vector<OwnerSnapshot> originals;
    for(unsigned variant=0;variant<6;++variant){originals.push_back(ownerExecute<baseline::OwnerSelection>(variant,own));const auto off=ownerExecute<instrumented::OwnerSelection>(variant,own);check(originals.back()==off,"OWNER_BASELINE_EQUALS_DIAGNOSTIC_OFF_ORDER_RETURN_LASTERROR");}
    const uint32_t build[8]={WOWTYPE_SEARCH_DIAG_BUILD_WORDS};
    check(diag::initialize(diag::runtime::g_block,build,GetCurrentProcessId(),1),"OWNER_FIXTURE_ONLY_ENABLE_LOCAL_BLOCK");
    for(unsigned variant=0;variant<6;++variant){const auto on=ownerExecute<instrumented::OwnerSelection>(variant,own);check(originals[variant]==on,"OWNER_BASELINE_EQUALS_DIAGNOSTIC_ON_ORDER_RETURN_LASTERROR");}
    const auto rows=published();
    check(!rows.empty()&&std::all_of(rows.begin(),rows.end(),[](const auto& r){return r.attempt==0&&r.stage>=2&&r.stage<=4;}),"OWNER_RECORDS_HONESTLY_UNASSOCIATED_ATTEMPT_ZERO");
    check(std::any_of(rows.begin(),rows.end(),[](const auto& r){return r.stage==2&&r.hr==E_ACCESSDENIED&&(r.stateBits&diag::RequestedOwner);}),"GETWND_FAILURE_NONNULL_OUTPARAM_RAW_HRESULT_PRESERVED");
    check(std::all_of(rows.begin(),rows.end(),[](const auto& r){return r.win32==0;}),"OWNER_HRESULT_DOES_NOT_SERIALIZE_STALE_LASTERROR");
    const auto before=diag::runtime::g_block.header.reserved;while(diag::runtime::beginShowAttempt()){}
    diag::runtime::owner(diag::Stage::OwnerGetWnd,S_OK,0,0);check(diag::runtime::g_block.header.reserved==before,"OWNER_LOGGING_STOPS_AT_ATTEMPT_CAP");
    DestroyWindow(own);
}
}
