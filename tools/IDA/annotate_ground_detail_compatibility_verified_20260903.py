"""Persist the verified D3D8 ground-detail compatibility contract into RF.i64."""

import hashlib, json, os, traceback
import ida_auto, ida_bytes, ida_funcs, ida_idaapi, ida_idp, ida_loader, ida_name, ida_nalt, ida_segment, idc

EXPECTED_EXE_SHA256="f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
MARKER="UNREALRED VERIFIED [ground-detail-compatibility-20260903]"
PRIOR_INIT_COMMENT="VERIFIED: Direct3D backend initialization resets depth-mode global 0x0187CD1C to 0, the internal value mapped to D3DZB_TRUE (ordinary Z buffering)."
PRIOR_WHITELIST_COMMENT="VERIFIED: Ground-detail compatibility whitelist. Set 0x01DAEDAC for PCI 1002:5144; 10DE with device>=0100; 121A when byte 0x01DAEDAA is clear and multitexture capability 0x01DAEDF4 is set; 102B:2527; or 104A:0010. The source-era rationale/name remains unknown."
PRIOR_MARK_COMMENT="VERIFIED: Mark device compatible for the dual-stage ground-detail mode (0x01DAEDAC = 1)."
PRIOR_CONSUMER_COMMENT="VERIFIED: Multitexture alone is insufficient: this branch also requires the device compatibility byte for the dual-stage detail mode."

FUNCTIONS={
 0x005C2F30:{"name":"rf_d3d8_initialize_backend","end":0x005C33A2,"body_sha256":"55020ed17b723434f7282976cbe22992a657bbd5c74cea9349ebe29c350eb6c6","before_names":("sub_5C2F30",),"before_comments":(PRIOR_INIT_COMMENT,),"comment":PRIOR_INIT_COMMENT+"\n"+MARKER+": Initializes D3D8 backend state and sets the dual-stage ground-detail compatibility byte for exactly five adapter predicates: 1002:5144; vendor 10DE with device >=0100; vendor 121A with the legacy restriction clear and multitexture available; 102B:2527; or 104A:0010."},
 0x005C33B0:{"name":"rf_d3d8_detect_capabilities_and_formats","end":0x005C3C6B,"body_sha256":"0fe4881dd873752638f3efa3ba536d995d6f9d7edbdf3ec6c41cc2cc93c16507","before_names":("sub_5C33B0",),"before_comments":("",),"comment":MARKER+": Detects D3D8 formats and capabilities. Multitexture is enabled only with at least two texture-blend stages and two simultaneous textures; a Voodoo2 name forces it off. This capability feeds the later adapter whitelist and projected-world-light dual-stage gate."},
}

GLOBALS={
 0x01DAED50:("rf_d3d8_adapter_vendor_id",("unk_1DAED50","rf_d3d8_adapter_vendor_id"),MARKER+": D3D adapter PCI vendor ID used by backend compatibility predicates."),
 0x01DAED54:("rf_d3d8_adapter_device_id",("unk_1DAED54","rf_d3d8_adapter_device_id"),MARKER+": D3D adapter PCI device ID paired with rf_d3d8_adapter_vendor_id."),
 0x01DAEDAC:("rf_d3d8_ground_detail_dual_stage_compatible",("unk_1DAEDAC","rf_d3d8_ground_detail_dual_stage_compatible"),MARKER+": Set by one five-clause adapter whitelist and read only by the projected-world-light dual-stage ground-detail gate."),
 0x01DAEDF4:("rf_d3d8_multitexture_available",("unk_1DAEDF4","rf_d3d8_multitexture_available"),MARKER+": Capability byte requiring at least two texture-blend stages and two simultaneous textures, with a Voodoo2 override to false."),
}

INSTRUCTIONS={
 0x005C31DB:("813d50edda0102100000",PRIOR_WHITELIST_COMMENT+"\n"+MARKER+": Begins the exact adapter whitelist with vendor 0x1002."),
 0x005C31E7:("813d54edda0144510000",MARKER+": Accepts vendor 0x1002 only for device 0x5144."),
 0x005C31F3:("813d50edda01de100000",MARKER+": Tests vendor 0x10DE."),
 0x005C31FF:("813d54edda0100010000",MARKER+": Accepts vendor 0x10DE when unsigned device ID is at least 0x0100."),
 0x005C320B:("813d50edda011a120000",MARKER+": Tests vendor 0x121A."),
 0x005C3217:("0fb605aaedda01",MARKER+": Vendor 0x121A is rejected when the legacy device-restriction byte is nonzero."),
 0x005C3222:("0fb60df4edda01",MARKER+": Vendor 0x121A additionally requires rf_d3d8_multitexture_available."),
 0x005C322D:("813d50edda012b100000",MARKER+": Tests vendor 0x102B."),
 0x005C3239:("813d54edda0127250000",MARKER+": Accepts vendor 0x102B only for device 0x2527."),
 0x005C3245:("813d50edda014a100000",MARKER+": Tests vendor 0x104A."),
 0x005C3251:("833d54edda0110",MARKER+": Accepts vendor 0x104A only for device 0x0010."),
 0x005C325A:("c605acedda0101",PRIOR_MARK_COMMENT+"\n"+MARKER+": Sole writer marks the adapter compatible after any accepted whitelist clause."),
 0x005C35FA:("c605f4edda0101",MARKER+": Sets multitexture available after both relevant capability counts reach at least two."),
 0x005C361C:("c605f4edda0100",MARKER+": Clears multitexture availability for insufficient stage/simultaneous-texture capability."),
 0x005C362C:("c605f4edda0100",MARKER+": Voodoo2-specific path forces multitexture availability off."),
 0x005E9A29:("0fb615acedda01",PRIOR_CONSUMER_COMMENT+"\n"+MARKER+": Sole consumer combines this byte with multitexture availability before selecting dual-stage ground detail."),
}

def sha256_file(path):
 d=hashlib.sha256()
 with open(path,"rb") as f:
  for b in iter(lambda:f.read(1024*1024),b""):d.update(b)
 return d.hexdigest()
def body_hash(a,b):return hashlib.sha256(ida_bytes.get_bytes(a,b-a) or b"").hexdigest()
def patches():
 out=[]
 def visit(ea,_p,_o,_n):out.append("0x%08X"%ea);return 0
 ida_bytes.visit_patched_bytes(0,ida_idaapi.BADADDR,visit);return out

def main():
 out=os.path.abspath(idc.ARGV[1]);os.makedirs(os.path.dirname(out),exist_ok=True);ida_auto.auto_wait()
 if sha256_file(ida_nalt.get_input_file_path())!=EXPECTED_EXE_SHA256:raise RuntimeError("RF.exe hash mismatch")
 if patches():raise RuntimeError("RF.i64 contains patched bytes")
 fail=[]
 for ea,u in sorted(FUNCTIONS.items()):
  f=ida_funcs.get_func(ea)
  if not f or f.start_ea!=ea or f.end_ea!=u["end"]:fail.append("boundary 0x%08X"%ea);continue
  if body_hash(ea,u["end"])!=u["body_sha256"]:fail.append("body 0x%08X"%ea)
  if ida_funcs.get_func_name(ea) not in u["before_names"]+(u["name"],):fail.append("name 0x%08X"%ea)
  if (ida_funcs.get_func_cmt(f,True) or "") not in u["before_comments"]+(u["comment"],):fail.append("comment 0x%08X"%ea)
  c=ida_name.get_name_ea(idc.BADADDR,u["name"])
  if c not in (idc.BADADDR,ea):fail.append("collision %s"%u["name"])
 for ea,(name,before,comment) in sorted(GLOBALS.items()):
  if not ida_segment.getseg(ea) or (idc.get_name(ea) or "") not in before:fail.append("global 0x%08X"%ea)
  if (ida_bytes.get_cmt(ea,True) or "") not in ("",comment):fail.append("global comment 0x%08X"%ea)
  c=ida_name.get_name_ea(idc.BADADDR,name)
  if c not in (idc.BADADDR,ea):fail.append("collision %s"%name)
 for ea,(expected,comment) in sorted(INSTRUCTIONS.items()):
  if (ida_bytes.get_bytes(ea,ida_bytes.get_item_size(ea)) or b"").hex()!=expected:fail.append("instruction 0x%08X"%ea)
  current=ida_bytes.get_cmt(ea,True) or "";accepted=("",comment)
  if "\n" in comment:accepted+=(comment.split("\n",1)[0],)
  if current not in accepted:fail.append("instruction comment 0x%08X"%ea)
 if fail:raise RuntimeError("Ground-detail-compatibility preflight failed: "+"; ".join(fail))
 report={"database":idc.get_idb_path(),"database_saved":False,"input_sha256":EXPECTED_EXE_SHA256,"patched_bytes_before":patches(),"functions":[],"globals":[],"instructions":[]}
 for ea,u in sorted(FUNCTIONS.items()):
  f=ida_funcs.get_func(ea);bn=ida_funcs.get_func_name(ea);bc=ida_funcs.get_func_cmt(f,True) or ""
  if bn!=u["name"] and not ida_name.set_name(ea,u["name"],ida_name.SN_FORCE|ida_name.SN_NOWARN):raise RuntimeError("name 0x%08X"%ea)
  if bc!=u["comment"] and not ida_funcs.set_func_cmt(f,u["comment"],True):raise RuntimeError("comment 0x%08X"%ea)
  report["functions"].append({"address":"0x%08X"%ea,"before_name":bn,"name":ida_funcs.get_func_name(ea),"before_comment":bc,"comment":ida_funcs.get_func_cmt(f,True) or "","body_sha256":body_hash(ea,u["end"])})
 for ea,(name,_before,comment) in sorted(GLOBALS.items()):
  bn=idc.get_name(ea) or "";bc=ida_bytes.get_cmt(ea,True) or ""
  if bn!=name and not ida_name.set_name(ea,name,ida_name.SN_FORCE|ida_name.SN_NOWARN):raise RuntimeError("global name 0x%08X"%ea)
  if bc!=comment and not ida_bytes.set_cmt(ea,comment,True):raise RuntimeError("global comment 0x%08X"%ea)
  report["globals"].append({"address":"0x%08X"%ea,"before_name":bn,"name":idc.get_name(ea) or "","before_comment":bc,"comment":ida_bytes.get_cmt(ea,True) or ""})
 for ea,(expected,comment) in sorted(INSTRUCTIONS.items()):
  before=ida_bytes.get_cmt(ea,True) or ""
  if before!=comment and not ida_bytes.set_cmt(ea,comment,True):raise RuntimeError("instruction 0x%08X"%ea)
  report["instructions"].append({"address":"0x%08X"%ea,"bytes":expected,"before_comment":before,"comment":ida_bytes.get_cmt(ea,True) or ""})
 if patches():raise RuntimeError("Database gained patched bytes")
 if not ida_loader.save_database(None,0):raise RuntimeError("IDA save failed")
 report["database_saved"]=True;report["patched_bytes_after"]=patches();report["failure_count"]=0
 with open(out,"w",encoding="utf-8") as f:json.dump(report,f,indent=2,sort_keys=True);f.write("\n")
 print("UNREALRED_GROUND_DETAIL_COMPATIBILITY_ANNOTATED functions=%d globals=%d instructions=%d failures=0"%(len(FUNCTIONS),len(GLOBALS),len(INSTRUCTIONS)))
try:main();idc.qexit(0)
except Exception:traceback.print_exc();ida_idp.process_config_directive("ABANDON_DATABASE=YES");idc.qexit(1)
