"""Refresh the RUDRA tracker's portable copy after changing project milestones."""
import json
from html import escape
from pathlib import Path

DOCS = Path(__file__).resolve().parents[1]/"docs"


def update(folder=DOCS):
    path = folder/"RUDRA-Progress.html"
    text = path.read_text(encoding="utf-8")
    data = json.loads((folder/"rudra-progress.js").read_text(encoding="utf-8-sig").split("=",1)[1].strip().removesuffix(";"))
    def replace(start,end,value):
        nonlocal text
        i = text.index(start)+len(start)
        j = text.index(end,i)
        text = text[:i]+value+text[j:]
    replace('id="snapshot">','</script>',json.dumps(data,indent=2,ensure_ascii=False).replace('<',r'\u003c'))
    rows = data["sections"]["Current work"]
    body = ["<h2>Saved project status</h2>","<p>Live checkboxes require a browser. Open RUDRA-Progress.html from the project docs folder.</p>"]
    body.append("<h3>"+escape(data['latest']+" complete / "+data['next']+" next / Release "+data['release'])+"</h3>")
    for row in rows:
        body.append("<p>"+("&#9745; " if row[2]=="Complete" else "&#9744; ")+escape(row[0]+"  "+row[1]+" — "+row[3])+"</p>")
    replace('<noscript>','</noscript>', '<style>main>:not(noscript){display:none}</style>'+"".join(body))
    if path.read_text(encoding="utf-8")!=text:
        path.write_text(text,encoding="utf-8")


if __name__=="__main__":
    update()
