"""Read-only probe for the D3D8 ground-detail capability/compatibility gate."""

import hashlib, json, os, traceback
import ida_auto, ida_bytes, ida_funcs, ida_hexrays, ida_idaapi, ida_idp, ida_lines, ida_loader, ida_nalt, idautils, idc

EXPECTED_EXE_SHA256="f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
GLOBALS=(0x01DAED50,0x01DAED54,0x01DAEDAC,0x01DAEDF4,0x01DAEDAA,0x01DAEE1C,0x01DAEE34)
TARGET_ADDRESSES={"d3d_initialization":0x005C31DB,"capability_initialization":0x005C3A02,"format_record_test":0x005920C0,"format_record_1_cleanup":0x0062F670,"format_record_2_cleanup":0x0062F680,"world_dynamic_light":0x005E9A1E}

def sha256_file(path):
 d=hashlib.sha256()
 with open(path,"rb") as f:
  for b in iter(lambda:f.read(1024*1024),b""): d.update(b)
 return d.hexdigest()

def patches():
 out=[]
 def visit(ea,_p,_o,_n):out.append("0x%08X"%ea);return 0
 ida_bytes.visit_patched_bytes(0,ida_idaapi.BADADDR,visit);return out

def insn(ea):
 n=ida_bytes.get_item_size(ea)
 return {"address":"0x%08X"%ea,"bytes":(ida_bytes.get_bytes(ea,n) or b"").hex(),"text":ida_lines.tag_remove(idc.generate_disasm_line(ea,0) or ""),"repeatable_comment":idc.get_cmt(ea,True) or ""}

def record(ea):
 f=ida_funcs.get_func(ea)
 if not f: raise RuntimeError("No function at 0x%08X"%ea)
 s=f.start_ea; body=ida_bytes.get_bytes(s,f.end_ea-s) or b""
 try:pseudo=str(ida_hexrays.decompile(s));error=""
 except Exception as exc:pseudo="";error=repr(exc)
 return {"start":"0x%08X"%s,"end":"0x%08X"%f.end_ea,"name":ida_funcs.get_func_name(s),"type":idc.get_type(s) or "","body_sha256":hashlib.sha256(body).hexdigest(),"repeatable_comment":ida_funcs.get_func_cmt(f,True) or "","pseudocode":pseudo,"decompile_error":error,"disassembly":[insn(i) for i in idautils.FuncItems(s)]}

def main():
 out=os.path.abspath(idc.ARGV[1]);os.makedirs(os.path.dirname(out),exist_ok=True);ida_loader.set_database_flag(ida_loader.DBFL_TEMP,True);ida_auto.auto_wait();ida_hexrays.init_hexrays_plugin()
 sha=sha256_file(ida_nalt.get_input_file_path())
 if sha!=EXPECTED_EXE_SHA256:raise RuntimeError("RF.exe hash mismatch")
 refs={}
 for g in GLOBALS:
  refs["0x%08X"%g]=[{"instruction":insn(ea),"function":"0x%08X"%ida_funcs.get_func(ea).start_ea if ida_funcs.get_func(ea) else "","name":ida_funcs.get_func_name(ida_funcs.get_func(ea).start_ea) if ida_funcs.get_func(ea) else ""} for ea in idautils.DataRefsTo(g)]
 starts={label:ida_funcs.get_func(ea).start_ea for label,ea in TARGET_ADDRESSES.items()}
 report={"probe_kind":"read_only_ground_detail_compatibility","database":idc.get_idb_path(),"input_sha256":sha,"patched_bytes":patches(),"global_refs":refs,
         "globals":{"0x%08X"%g:{"name":idc.get_name(g) or "","repeatable_comment":idc.get_cmt(g,True) or "","dword":ida_bytes.get_dword(g),"byte":ida_bytes.get_byte(g)} for g in GLOBALS},
         "global_format_init_window":[insn(ea) for ea in idautils.Heads(0x0062E8E0,0x0062E980)],
         "option_init_ranges":{
          "voodoo":{"start":"0x0062E910","end":"0x0062E938","name":idc.get_name(0x0062E910) or "","body_sha256":hashlib.sha256(ida_bytes.get_bytes(0x0062E910,0x28) or b"").hexdigest()},
          "voodoo3":{"start":"0x0062E940","end":"0x0062E968","name":idc.get_name(0x0062E940) or "","body_sha256":hashlib.sha256(ida_bytes.get_bytes(0x0062E940,0x28) or b"").hexdigest()},
         },
         "targets":{label:record(ea) for label,ea in starts.items()}}
 with open(out,"w",encoding="utf-8") as f:json.dump(report,f,indent=2,sort_keys=True);f.write("\n")
 print("UNREALRED_GROUND_DETAIL_COMPATIBILITY_PROBE targets=%d patches=%d"%(len(starts),len(report["patched_bytes"])))

try:main();idc.qexit(0)
except Exception:traceback.print_exc();ida_idp.process_config_directive("ABANDON_DATABASE=YES");idc.qexit(1)
