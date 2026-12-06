"""Mainline Shell procedural icon model. x/y are in a design viewBox of 48 units."""
from xml.etree.ElementTree import Element,tostring

def element(kind, attrs, fill=True, sw=3.3):
    a={k:str(v) for k,v in attrs.items()}
    a.update(fill='white' if fill else 'none',stroke='none' if fill else 'white')
    if not fill:a.update({'stroke-width':str(sw),'stroke-linecap':'round','stroke-linejoin':'round'})
    return tostring(Element(kind,a),encoding='unicode')
def path(d,fill=True,sw=3.3):return element('path',{'d':d},fill,sw)
def rect(x,y,w,h,r=0,fill=True,sw=3.3):return element('rect',dict(x=x,y=y,width=w,height=h,rx=r),fill,sw)
def circ(x,y,r,fill=True,sw=3.3):return element('circle',dict(cx=x,cy=y,r=r),fill,sw)
def layer(color,shape,depth=1,opacity=1,role='body'):
    return dict(pigment=color,mask=shape,height=depth,opacity=opacity,role=role)

def svg_move(markup):
    # Center the entire range of a 47x29 mobile demo inside the atlas viewBox.
    return '<g transform="translate(2.3 9.2) scale(.91)">'+markup+'</g>'
def optic(pigment,mask,h,opacity,role):
    return layer(pigment,svg_move(mask),h,opacity,role)
def layers(mode,t):
    e=1-(1-t)**3
    x,y,w,h=10,8,29,21
    back_alpha,front_alpha=95,255
    if mode in ('zoom','blur'):
        w=15+int(14*e+.5);h=11+int(10*e+.5)
    if mode=='slide':x+=int((1-e)*8+.5)
    if mode in ('fade','dissolve'):
        back_alpha+=int((1-e)*100);front_alpha=100+int(155*e)
    out=[]
    if mode=='blur':out.append(optic('ice',rect(0,0,29,21,4),.34,75/255,'back veil'))
    if mode in ('fade','dissolve'):
        out.append(optic('lagoon',rect(x,y,w,h,4),.34,(65 if mode=='dissolve' else 32)/255,'front veil'))
    out.extend([optic('slate',rect(0,0,29,21,4,False,1.25),.68,back_alpha/255,'back outline'),
                optic('petrol',rect(x,y,w,h,4,False,2.0),1,front_alpha/255,'front outline')])
    if mode in ('slide','zoom','blur'):
        zoom=mode!='slide'; ax=x+w-7; ay=y+(6 if zoom else int(h/2))
        points=f"M{ax-8},{ay+(7 if zoom else 0)} L{ax},{ay} M{ax-5},{ay-(0 if zoom else 4)} L{ax},{ay} L{ax-(0 if zoom else 5)},{ay+4}"
        out.append(optic('lagoon',path(points,False,1.15),.76,1,'direction'))
    return out

def motion_sample(mode, elapsed_ms=1100, active=True):
    if mode not in ("zoom", "blur", "slide", "fade", "dissolve", "off"):
        raise ValueError(mode)
    progress = max(0., min(1., elapsed_ms / 1100.)) if active else 1.
    return layers(mode, progress)

def tab_counter(value):
    if not 1 <= value <= 12:
        raise ValueError("This snapshot supports 1..12 tabs")
    return {"frame": "rounded rect from existing browser toolbar", "ink": str(value), "accessible_role": "button", "accessible_text": f"Tabs: {value}"}

if __name__ == "__main__":
    import json,sys
    if sys.argv[1] == "tabs":
        item = tab_counter(int(sys.argv[2]))
    else:
        item = motion_sample(sys.argv[1], float(sys.argv[2]))
    print(json.dumps(item, indent=2))
