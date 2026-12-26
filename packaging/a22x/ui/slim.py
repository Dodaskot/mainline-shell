#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""slim.py REPO: leave out what no phone installs (tests, examples, documentation, headers) and make Packages and Release anew. Refuses when a package that stays needs one that goes."""
import sys,re,hashlib,pathlib
r=pathlib.Path(sys.argv[1]); st=[s for s in (r/'Packages').read_text().split('\n\n') if s.strip()]
f=lambda s,k:(re.search(rf'^{k}: (.*)$',s,re.M) or [0,''])[1]
gone=lambda n:bool(re.search(r'(-tests|-examples|-doc|-dev|-dbgsym|-udeb)$',n)) or n.startswith('gir1.2-') and n.endswith('-dev')
keep=[s for s in st if not gone(f(s,'Package'))]; out={f(s,'Package') for s in st if gone(f(s,'Package'))}
for s in keep:
    for k in ('Depends','Pre-Depends'):
        for alt in f(s,k).split(','):
            names=[re.sub(r'[ (:].*','',a.strip()) for a in alt.split('|')]
            if names and all(n in out for n in names) and names!=['']: sys.exit(f"{f(s,'Package')} needs {names}")
for s in st:
    if s not in keep: (r/f(s,'Filename').removeprefix('./')).unlink()
(r/'Packages').write_text('\n\n'.join(keep)+'\n\n'); b=(r/'Packages').read_bytes(); old=(r/'Release').read_text()
rel=re.sub(r'(?m)^(MD5Sum|SHA1|SHA256|SHA512):\n(?: .*\n)*','',old)
for k,h in (('MD5Sum','md5'),('SHA1','sha1'),('SHA256','sha256'),('SHA512','sha512')): rel+=f'{k}:\n {hashlib.new(h,b).hexdigest()} {len(b)} Packages\n'
(r/'Release').write_text(rel); print(r.parent.name,len(st),'->',len(keep))
(r/'SHA256SUMS').write_text(''.join(f'{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.name}\n' for p in sorted(r.iterdir()) if p.name!='SHA256SUMS'))
