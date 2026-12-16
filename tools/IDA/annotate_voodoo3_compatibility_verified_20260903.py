"""Persist the verified retail Voodoo3 compatibility contract into RF.i64."""
import hashlib,json,os,traceback
import ida_auto,ida_bytes,ida_funcs,ida_idaapi,ida_idp,ida_loader,ida_name,ida_nalt,ida_segment,idc

EXPECTED_EXE_SHA256="f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
MARKER="UNREALRED VERIFIED [voodoo3-compatibility-20260903]"
WRONG_ACCESSOR_NAME="?MarkedForDetachment@?$WorkStealingQueue@V_UnrealizedChore@details@Concurrency@@V_CriticalNonReentrantLock@23@@details@Concurrency@@QBE_NXZ"
PRIOR_WHITELIST_READ="UNREALRED VERIFIED [ground-detail-compatibility-20260903]: Vendor 0x121A is rejected when the legacy device-restriction byte is nonzero."

FUNCTIONS={
 0x005920C0:{"name":"rf_command_line_bool_option_is_enabled","end":0x005920D1,"body_sha256":"2caef4d734ae0e701a3a1f8f71f9fc48ff3b24d5b4a5b1eaf89f4efc641a65ee","materialize":False,"before_names":(WRONG_ACCESSOR_NAME,),"before_comments":("",),"comment":MARKER+": Corrects a false concurrency-library signature. Returns byte +0x14 from RF's command-line Boolean-option record; callers use it for the registered -voodoo and -voodoo3 options."},
 0x0062E910:{"name":"rf_initialize_voodoo_option","end":0x0062E938,"body_sha256":"03a787cf61d714de61093674529deb72ad92fc96cac1fbfcb15021c65f6650ac","materialize":True,"before_names":("",),"before_comments":("",),"comment":MARKER+": Constructs the global Boolean command-line option record for -voodoo and registers its cleanup routine with atexit."},
 0x0062E940:{"name":"rf_initialize_voodoo3_option","end":0x0062E968,"body_sha256":"a76dead865cb2c55e1dbca3c1f94d6281f587572d515386198303be97d35da1d","materialize":True,"before_names":("",),"before_comments":("",),"comment":MARKER+": Constructs the global Boolean command-line option record for -voodoo3 and registers its cleanup routine with atexit."},
 0x0062F670:{"name":"rf_cleanup_voodoo_option","end":0x0062F67F,"body_sha256":"05111e4f75816460bd20f3135fa400e97860ff170d837caf2fa68af3ae5e6515","materialize":False,"before_names":("sub_62F670",),"before_comments":("",),"comment":MARKER+": Destroys the global -voodoo Boolean-option record during process exit."},
 0x0062F680:{"name":"rf_cleanup_voodoo3_option","end":0x0062F68F,"body_sha256":"cc2226bb168ceed17bdcfece839409497e7f85def3f5fd566eab5cc1779e31cb","materialize":False,"before_names":("sub_62F680",),"before_comments":("",),"comment":MARKER+": Destroys the global -voodoo3 Boolean-option record during process exit."},
}
GLOBALS={
 0x01DAEDAA:("rf_d3d8_voodoo3_compatibility_mode",("unk_1DAEDAA","rf_d3d8_voodoo3_compatibility_mode"),MARKER+": Legacy Voodoo3 render-state workaround byte. Set for device 0x0005 or the -voodoo3/strong legacy-detection paths; disqualifies vendor 0x121A from dual-stage ground detail and changes stage-1 ALPHAARG2 in texture modes 5, 6, 8, and 9."),
 0x01DAEE1C:("rf_option_voodoo",("unk_1DAEE1C","rf_option_voodoo"),MARKER+": Global Boolean command-line option record registered under -voodoo."),
 0x01DAEE34:("rf_option_voodoo3",("unk_1DAEE34","rf_option_voodoo3"),MARKER+": Global Boolean command-line option record registered under -voodoo3."),
}
INSTRUCTIONS={
 0x005920CA:("8a4014",MARKER+": Returns the Boolean option record's enabled byte at +0x14."),
 0x005C3217:("0fb605aaedda01",PRIOR_WHITELIST_READ+"\n"+MARKER+": The byte is specifically RF's Voodoo3 compatibility mode."),
 0x005C398D:("813d50edda011a120000",MARKER+": Begins legacy 3dfx admission with PCI vendor 0x121A."),
 0x005C39AC:("b91ceeda01",MARKER+": Tests the registered -voodoo option as a general legacy 3dfx path."),
 0x005C39BD:("b934eeda01",MARKER+": Tests -voodoo3 as a Voodoo3-specific compatibility request."),
 0x005C39CE:("833d54edda0105",MARKER+": PCI device 0x0005 selects the Voodoo3-specific workaround subset."),
 0x005C39EA:("b934eeda01",MARKER+": The inner subset tests -voodoo3 again before setting Voodoo3 compatibility mode."),
 0x005C3A02:("c605aaedda0101",MARKER+": Sets the Voodoo3 compatibility-mode byte for the verified inner legacy-device predicates."),
 0x005D1552:("0fb615aaedda01",MARKER+": Texture mode 6 uses stage-1 ALPHAARG2=TEXTURE in Voodoo3 mode, otherwise TFACTOR."),
 0x005D1838:("0fb60daaedda01",MARKER+": Texture mode 5 uses stage-1 ALPHAARG2=TEXTURE in Voodoo3 mode, otherwise TFACTOR."),
 0x005D1B24:("0fb605aaedda01",MARKER+": Texture mode 8 uses stage-1 ALPHAARG2=TEXTURE in Voodoo3 mode, otherwise CURRENT."),
 0x005D1E0A:("0fb615aaedda01",MARKER+": Texture mode 9 uses stage-1 ALPHAARG2=TEXTURE in Voodoo3 mode, otherwise CURRENT."),
 0x0062E91A:("6814426400",MARKER+": Registers the literal command-line spelling -voodoo."),
 0x0062E91F:("b91ceeda01",MARKER+": Constructs rf_option_voodoo."),
 0x0062E94A:("681c426400",MARKER+": Registers the literal command-line spelling -voodoo3."),
 0x0062E94F:("b934eeda01",MARKER+": Constructs rf_option_voodoo3."),
}

def sha(path):
 d=hashlib.sha256()
 with open(path,"rb") as f:
  for b in iter(lambda:f.read(1024*1024),b""):d.update(b)
 return d.hexdigest()
def body(a,b):return hashlib.sha256(ida_bytes.get_bytes(a,b-a) or b"").hexdigest()
def patches():
 out=[]
 def visit(ea,_p,_o,_n):out.append("0x%08X"%ea);return 0
 ida_bytes.visit_patched_bytes(0,ida_idaapi.BADADDR,visit);return out
def main():
 out=os.path.abspath(idc.ARGV[1]);os.makedirs(os.path.dirname(out),exist_ok=True);ida_auto.auto_wait()
 if sha(ida_nalt.get_input_file_path())!=EXPECTED_EXE_SHA256:raise RuntimeError("RF.exe hash mismatch")
 if patches():raise RuntimeError("RF.i64 contains patched bytes")
 fail=[]
 for ea,u in sorted(FUNCTIONS.items()):
  f=ida_funcs.get_func(ea)
  if u["materialize"]:
   if f and (f.start_ea!=ea or f.end_ea!=u["end"]):fail.append("boundary 0x%08X"%ea)
  elif not f or f.start_ea!=ea or f.end_ea!=u["end"]:fail.append("boundary 0x%08X"%ea);continue
  if body(ea,u["end"])!=u["body_sha256"]:fail.append("body 0x%08X"%ea)
  n=ida_funcs.get_func_name(ea) if f else (idc.get_name(ea) or "")
  if n not in u["before_names"]+(u["name"],):fail.append("name 0x%08X"%ea)
  c=ida_funcs.get_func_cmt(f,True) if f else ""
  if (c or "") not in u["before_comments"]+(u["comment"],):fail.append("comment 0x%08X"%ea)
  hit=ida_name.get_name_ea(idc.BADADDR,u["name"])
  if hit not in (idc.BADADDR,ea):fail.append("collision %s"%u["name"])
 for ea,(n,before,c) in sorted(GLOBALS.items()):
  if not ida_segment.getseg(ea) or (idc.get_name(ea) or "") not in before:fail.append("global 0x%08X"%ea)
  if (ida_bytes.get_cmt(ea,True) or "") not in ("",c):fail.append("global comment 0x%08X"%ea)
  hit=ida_name.get_name_ea(idc.BADADDR,n)
  if hit not in (idc.BADADDR,ea):fail.append("collision %s"%n)
 for ea,(b,c) in sorted(INSTRUCTIONS.items()):
  if (ida_bytes.get_bytes(ea,ida_bytes.get_item_size(ea)) or b"").hex()!=b:fail.append("instruction 0x%08X"%ea)
  cur=ida_bytes.get_cmt(ea,True) or "";accepted=("",c)
  if "\n" in c:accepted+=(c.split("\n",1)[0],)
  if cur not in accepted:fail.append("instruction comment 0x%08X"%ea)
 if fail:raise RuntimeError("Voodoo3-compatibility preflight failed: "+"; ".join(fail))
 R={"database":idc.get_idb_path(),"database_saved":False,"input_sha256":EXPECTED_EXE_SHA256,"patched_bytes_before":patches(),"functions":[],"globals":[],"instructions":[],"materialized_function_count":0}
 for ea,u in sorted(FUNCTIONS.items()):
  if not ida_funcs.get_func(ea):
   if not ida_funcs.add_func(ea,u["end"]):raise RuntimeError("materialize 0x%08X"%ea)
   R["materialized_function_count"]+=1
  f=ida_funcs.get_func(ea);bn=ida_funcs.get_func_name(ea);bc=ida_funcs.get_func_cmt(f,True) or ""
  if bn!=u["name"] and not ida_name.set_name(ea,u["name"],ida_name.SN_FORCE|ida_name.SN_NOWARN):raise RuntimeError("name 0x%08X"%ea)
  if bc!=u["comment"] and not ida_funcs.set_func_cmt(f,u["comment"],True):raise RuntimeError("comment 0x%08X"%ea)
  R["functions"].append({"address":"0x%08X"%ea,"before_name":bn,"name":ida_funcs.get_func_name(ea),"before_comment":bc,"comment":ida_funcs.get_func_cmt(f,True) or "","body_sha256":body(ea,u["end"])})
 for ea,(n,_before,c) in sorted(GLOBALS.items()):
  bn=idc.get_name(ea) or "";bc=ida_bytes.get_cmt(ea,True) or ""
  if bn!=n and not ida_name.set_name(ea,n,ida_name.SN_FORCE|ida_name.SN_NOWARN):raise RuntimeError("global name 0x%08X"%ea)
  if bc!=c and not ida_bytes.set_cmt(ea,c,True):raise RuntimeError("global comment 0x%08X"%ea)
  R["globals"].append({"address":"0x%08X"%ea,"before_name":bn,"name":idc.get_name(ea) or "","before_comment":bc,"comment":ida_bytes.get_cmt(ea,True) or ""})
 for ea,(b,c) in sorted(INSTRUCTIONS.items()):
  before=ida_bytes.get_cmt(ea,True) or ""
  if before!=c and not ida_bytes.set_cmt(ea,c,True):raise RuntimeError("instruction 0x%08X"%ea)
  R["instructions"].append({"address":"0x%08X"%ea,"bytes":b,"before_comment":before,"comment":ida_bytes.get_cmt(ea,True) or ""})
 if patches():raise RuntimeError("Database gained patched bytes")
 if not ida_loader.save_database(None,0):raise RuntimeError("IDA save failed")
 R["database_saved"]=True;R["patched_bytes_after"]=patches();R["failure_count"]=0
 with open(out,"w",encoding="utf-8") as f:json.dump(R,f,indent=2,sort_keys=True);f.write("\n")
 print("UNREALRED_VOODOO3_COMPATIBILITY_ANNOTATED functions=%d globals=%d instructions=%d failures=0"%(len(FUNCTIONS),len(GLOBALS),len(INSTRUCTIONS)))
try:main();idc.qexit(0)
except Exception:traceback.print_exc();ida_idp.process_config_directive("ABANDON_DATABASE=YES");idc.qexit(1)
