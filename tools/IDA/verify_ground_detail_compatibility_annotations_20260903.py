"""Clean-reopen verifier for ground-detail compatibility annotations."""
import ast,hashlib,json,os,traceback
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from unrealred_annotation_contracts import (
    current_function_name, function_contract_present, required_contract_lines_present,
)
import ida_auto,ida_bytes,ida_funcs,ida_idaapi,ida_idp,ida_nalt,idc

def load(path):
 t=ast.parse(path.read_text(encoding="utf-8"),filename=str(path));r={}
 literals={"EXPECTED_EXE_SHA256","MARKER","PRIOR_INIT_COMMENT","PRIOR_WHITELIST_COMMENT","PRIOR_MARK_COMMENT","PRIOR_CONSUMER_COMMENT"}
 for n in t.body:
  if not isinstance(n,ast.Assign) or len(n.targets)!=1 or not isinstance(n.targets[0],ast.Name):continue
  k=n.targets[0].id
  if k in literals:r[k]=ast.literal_eval(n.value)
  elif k in {"FUNCTIONS","GLOBALS","INSTRUCTIONS"}:r[k]=eval(compile(ast.Expression(n.value),str(path),"eval"),{"__builtins__":{}},r)
 return r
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
 root=Path(os.environ["UNREALRED_ROOT"]).resolve();T=load(root/"tools/IDA/annotate_ground_detail_compatibility_verified_20260903.py");out=os.path.abspath(idc.ARGV[1]);ida_auto.auto_wait();s=sha(ida_nalt.get_input_file_path())
 if s!=T["EXPECTED_EXE_SHA256"]:raise RuntimeError("RF.exe hash mismatch")
 R={"database":idc.get_idb_path(),"input_sha256":s,"clean_reopen_verified":False,"patched_bytes":patches(),"functions":[],"globals":[],"instructions":[]}
 for ea,u in sorted(T["FUNCTIONS"].items()):
  f=ida_funcs.get_func(ea);e={"address":"0x%08X"%ea,"function_start_ok":bool(f and f.start_ea==ea),"function_end_ok":bool(f and f.end_ea==u["end"]),"body_hash_ok":body(ea,u["end"])==u["body_sha256"],"name_ok":bool(f and ida_funcs.get_func_name(ea)==current_function_name(ea,u["name"])),"comment_ok":bool(f and function_contract_present(ea,ida_funcs.get_func_cmt(f,True),u["comment"]))};e["verified"]=all(v for k,v in e.items() if k.endswith("_ok"));R["functions"].append(e)
 for ea,(name,_before,comment) in sorted(T["GLOBALS"].items()):
  e={"address":"0x%08X"%ea,"name_ok":(idc.get_name(ea) or "")==name,"comment_ok":required_contract_lines_present(ida_bytes.get_cmt(ea,True),comment)};e["verified"]=e["name_ok"] and e["comment_ok"];R["globals"].append(e)
 for ea,(expected,comment) in sorted(T["INSTRUCTIONS"].items()):
  e={"address":"0x%08X"%ea,"bytes_ok":(ida_bytes.get_bytes(ea,ida_bytes.get_item_size(ea)) or b"").hex()==expected,"comment_ok":required_contract_lines_present(ida_bytes.get_cmt(ea,True),comment)};e["verified"]=e["bytes_ok"] and e["comment_ok"];R["instructions"].append(e)
 fail=[e for sec in ("functions","globals","instructions") for e in R[sec] if not e["verified"]]
 if R["patched_bytes"]:fail.append({"patched_bytes":R["patched_bytes"]})
 R["failure_count"]=len(fail);R["clean_reopen_verified"]=not fail
 with open(out,"w",encoding="utf-8") as f:json.dump(R,f,indent=2,sort_keys=True);f.write("\n")
 print("UNREALRED_GROUND_DETAIL_COMPATIBILITY_VERIFY functions=%d globals=%d instructions=%d failures=%d"%(len(R["functions"]),len(R["globals"]),len(R["instructions"]),len(fail)))
 if fail:raise RuntimeError("Ground-detail compatibility verification failed")
try:main();ida_idp.process_config_directive("ABANDON_DATABASE=YES");idc.qexit(0)
except Exception:traceback.print_exc();ida_idp.process_config_directive("ABANDON_DATABASE=YES");idc.qexit(1)
