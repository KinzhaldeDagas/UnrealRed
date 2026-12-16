"""Clean-reopen verifier for the packed render-state layout annotations."""

import ast, hashlib, json, os, traceback
from pathlib import Path
import ida_auto, ida_bytes, ida_funcs, ida_idaapi, ida_idp, ida_nalt, idc

def load_tables(path):
    tree=ast.parse(path.read_text(encoding="utf-8"),filename=str(path)); result={}
    for node in tree.body:
        if not isinstance(node,ast.Assign) or len(node.targets)!=1 or not isinstance(node.targets[0],ast.Name): continue
        name=node.targets[0].id
        if name in {"EXPECTED_EXE_SHA256","MARKER","PRIOR_PACK_COMMENT"}: result[name]=ast.literal_eval(node.value)
        elif name in {"FUNCTIONS","INSTRUCTIONS"}:
            result[name]=eval(compile(ast.Expression(node.value),str(path),"eval"),{"__builtins__":{}},result)
    return result

def sha256_file(path):
    d=hashlib.sha256()
    with open(path,"rb") as f:
        for b in iter(lambda:f.read(1024*1024),b""): d.update(b)
    return d.hexdigest()

def body_hash(start,end): return hashlib.sha256(ida_bytes.get_bytes(start,end-start) or b"").hexdigest()

def patched_addresses():
    out=[]
    def visit(ea,_p,_o,_n): out.append("0x%08X"%ea); return 0
    ida_bytes.visit_patched_bytes(0,ida_idaapi.BADADDR,visit); return out

def main():
    root=Path(os.environ["UNREALRED_ROOT"]).resolve()
    tables=load_tables(root/"tools/IDA/annotate_packed_render_state_layout_verified_20260903.py")
    report_path=os.path.abspath(idc.ARGV[1]); ida_auto.auto_wait(); input_sha=sha256_file(ida_nalt.get_input_file_path())
    if input_sha!=tables["EXPECTED_EXE_SHA256"]: raise RuntimeError("RF.exe hash mismatch")
    report={"database":idc.get_idb_path(),"input_sha256":input_sha,"clean_reopen_verified":False,
            "patched_bytes":patched_addresses(),"functions":[],"instructions":[]}
    for ea,u in sorted(tables["FUNCTIONS"].items()):
        f=ida_funcs.get_func(ea)
        entry={"address":"0x%08X"%ea,"function_start_ok":bool(f and f.start_ea==ea),
               "function_end_ok":bool(f and f.end_ea==u["end"]),"body_hash_ok":body_hash(ea,u["end"])==u["body_sha256"],
               "name_ok":bool(f and ida_funcs.get_func_name(ea)==u["name"]),
               "comment_ok":bool(f and (ida_funcs.get_func_cmt(f,True) or "")==u["comment"])}
        entry["verified"]=all(v for k,v in entry.items() if k.endswith("_ok")); report["functions"].append(entry)
    for ea,(expected,comment) in sorted(tables["INSTRUCTIONS"].items()):
        entry={"address":"0x%08X"%ea,"bytes_ok":(ida_bytes.get_bytes(ea,ida_bytes.get_item_size(ea)) or b"").hex()==expected,
               "comment_ok":(ida_bytes.get_cmt(ea,True) or "")==comment}
        entry["verified"]=entry["bytes_ok"] and entry["comment_ok"]; report["instructions"].append(entry)
    failures=[e for section in ("functions","instructions") for e in report[section] if not e["verified"]]
    if report["patched_bytes"]: failures.append({"patched_bytes":report["patched_bytes"]})
    report["failure_count"]=len(failures); report["clean_reopen_verified"]=not failures
    with open(report_path,"w",encoding="utf-8") as f: json.dump(report,f,indent=2,sort_keys=True); f.write("\n")
    print("UNREALRED_PACKED_RENDER_STATE_LAYOUT_VERIFY functions=%d instructions=%d failures=%d"%(len(report["functions"]),len(report["instructions"]),len(failures)))
    if failures: raise RuntimeError("Packed-render-state-layout verification failed")

try: main(); ida_idp.process_config_directive("ABANDON_DATABASE=YES"); idc.qexit(0)
except Exception: traceback.print_exc(); ida_idp.process_config_directive("ABANDON_DATABASE=YES"); idc.qexit(1)
