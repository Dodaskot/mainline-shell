#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check desktop Files dialogs, logical geometry, keyboard input and real results."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import select
import subprocess
import time

from PIL import Image, ImageStat
from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import VirtualPointer, wait_for

LEFT, CENTER, RIGHT = 'HEADLESS-1', 'HEADLESS-2', 'HEADLESS-3'
FILES = 'org.dodaskot.MainlineShell.Files'


def top_rim_luminance(frame, left, top, width):
    """Sample the groove, inner highlight and fill in the same central strip."""
    gray = frame.crop((left+width//3,top,left+width*2//3,top+14)).convert('L')
    return {
        'groove': round(ImageStat.Stat(gray.crop((0,2,gray.width,3))).mean[0],1),
        'highlight': round(ImageStat.Stat(gray.crop((0,4,gray.width,5))).mean[0],1),
        'fill': round(ImageStat.Stat(gray.crop((0,10,gray.width,14))).mean[0],1),
    }


def exercise(stage, out, gpu):
    import gi
    gi.require_version('Atspi', '2.0')
    from gi.repository import Atspi, GLib

    runtime = Path(os.environ['XDG_RUNTIME_DIR'])
    home = runtime/'home'
    config = Path(os.environ['XDG_CONFIG_HOME'])
    (config/'mainline-shell').mkdir(mode=0o700,parents=True)
    (config/'mainline-shell/settings.json').write_text(json.dumps(
        {'language':0,'theme':'daylight','animation':5,'effects':2 if gpu else 1}))
    (config/'mainline-shell/desktop.json').write_text('{"panel_defaults":{"height":38,"dock_mode":"always"}}')
    (config/'user-dirs.dirs').write_text('XDG_DOCUMENTS_DIR="$HOME/Documents"\nXDG_DOWNLOAD_DIR="$HOME/Downloads"\n')
    for folder in ('Documents','Downloads'):
        (home/folder).mkdir(parents=True,exist_ok=True)
    (home/'Documents'/'probe.txt').write_text('Search fixture\n')
    (home/'Documents'/'other.txt').write_text('Synthetic second document\n')
    (home/'Documents'/'probe-directory').mkdir()
    (home/'Documents'/'файл.txt').write_text('Unicode search fixture\n')
    (home/'Downloads'/'downloaded.txt').write_text('Dialog navigation fixture\n')
    lib = stage/'lib/mainline-shell'
    control = lib/'mainline-desktop-control'
    env = dict(os.environ, HOME=str(home), MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT='1', MAINLINE_SHELL_DESKTOP='1',
               MAINLINE_SHELL_GPU=str(lib/'glass_gpu') if gpu else '0', WLR_HEADLESS_OUTPUTS='3', GDK_BACKEND='wayland', GTK_USE_PORTAL='0',
               DBUS_SYSTEM_BUS_ADDRESS=f'unix:path={runtime}/absent-system', XKB_DEFAULT_LAYOUT='us')
    env.pop('MAINLINE_SHELL_SESSION_PROFILE',None)
    subprocess.run(['gdbus','call','--session','--dest','org.a11y.Bus','--object-path','/org/a11y/bus',
                    '--method','org.freedesktop.DBus.Properties.Set','org.a11y.Status','IsEnabled','<true>'],
                   env=env,capture_output=True,check=True,timeout=4)
    Atspi.init(); registry=Atspi.get_desktop(0)
    receipt={'stage':str(stage),'gpu_requested':gpu,'geometry':{},'checks':{}}
    with ExitStack() as stack:
        compositor=stack.enter_context(process([lib/'mainline-compositor','--headless-test'],env,out/'compositor.log'))
        env['WAYLAND_DISPLAY']=wait_for(lambda:next((p.name for p in runtime.glob('wayland-*') if p.is_socket()),None),
                                        'private Wayland',compositor)
        def run(*cmd): return subprocess.check_output(cmd,env=env,timeout=6)
        def state(): return json.loads(run(control,'state'))
        def output(name): return next(item for item in state()['outputs'] if item['name']==name)
        def window(app=FILES): return next((w for w in state()['windows'] if w['app']==app and w['rect']['width']),None)
        def manage(action,*args): return run(control,'window',str(window()['id']),action,*args)
        run('wlr-randr','--output',LEFT,'--custom-mode','1920x1080@60Hz','--transform','270','--scale','1','--pos','0,0',
            '--output',CENTER,'--custom-mode','2560x1440@60Hz','--transform','normal','--scale','1','--pos','1080,240',
            '--output',RIGHT,'--custom-mode','1920x1080@60Hz','--transform','90','--scale','1.25','--pos','3640,0')
        shell=stack.enter_context(process([lib/'native-session-start'],dict(env,WAYLAND_DEBUG='client'),out/'chrome-wayland.log'))
        def chrome_painted():
            path=out/'desktop-ready.png'
            run('grim','-s','1','-l','1','-o',CENTER,path)
            with Image.open(path) as frame:
                top, body, dock=(frame.getpixel((frame.width//2,y))[:3]
                                 for y in (10,frame.height//2,frame.height-22))
                return max(top)>30 and max(body)>10 and max(dock)>30
        wait_for(chrome_painted,'native QHD wallpaper and panels',shell)
        run(control,'focus-output',CENTER)
        files=stack.enter_context(process([stage/'bin/mainline-shell','--desktop-page','files'],
                                          dict(env,MAINLINE_SHELL_SIZE='1160x720',MAINLINE_SHELL_PROFILE='1',WAYLAND_DEBUG='client'),out/'files-wayland.log'))
        keyboard=stack.enter_context(subprocess.Popen([build_input(runtime)],env=env,stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True,bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout],[],[],4)[0] and keyboard.stdout.readline().strip()=='ready'
        pointer=stack.enter_context(closing(VirtualPointer(runtime,env)))

        def find(name, role=None, place=False):
            while GLib.MainContext.default().iteration(False): pass
            def visit(node):
                if node is None:return None
                try:
                    node.clear_cache()
                    if (node.get_name()==name and (role is None or node.get_role()==role)
                            and node.get_state_set().contains(Atspi.StateType.SHOWING)
                            and (not place or node.get_extents(Atspi.CoordType.WINDOW).x<100)):
                        return node
                    for index in range(node.get_child_count()):
                        if result:=visit(node.get_child_at_index(index)):return result
                except GLib.Error:return None
            try:
                for index in range(registry.get_child_count()):
                    app=registry.get_child_at_index(index)
                    if app and app.get_process_id()==files.pid:
                        if result:=visit(app):return result
            except GLib.Error:return None

        def key(code,mods=0,group=0):
            for token in (f'm {mods} {group}',f'k {code} 1',f'k {code} 0','m 0 0'):
                keyboard.stdin.write(token+'\n');keyboard.stdin.flush()
                assert select.select([keyboard.stdout],[],[],4)[0] and keyboard.stdout.readline().strip()=='ok'
        def move(x,y):
            rectangles=[o['rect'] for o in state()['outputs'] if o['active']]
            width=max(r['x']+r['width'] for r in rectangles);height=max(r['y']+r['height'] for r in rectangles)
            pointer.send(f'move {x} {y} {width} {height}')
        def click(point):
            move(*point); time.sleep(.10); pointer.send('press'); pointer.send('release')
        def control_box(name, role=None, place=False):
            item=wait_for(lambda:find(name,role,place),name,files)
            area=item.get_extents(Atspi.CoordType.WINDOW)
            return area
        def open_control(name, place=False):
            box=control_box(name,place=place); rect=window()['rect']
            assert box.width>0 and box.height>0, (name,box,rect)
            click((rect['x']+box.x+box.width//2,rect['y']+box.y+box.height//2))
            print(f'Activated {name} at ({box.x}, {box.y})',flush=True)
        def capture(tag,display):
            path=out/f'{tag}-{display}.png';run('grim','-s','1','-l','1','-o',display,path)
            with Image.open(path) as frame:return frame.convert('RGB')

        def save():
            (out/'receipt.json').write_text(json.dumps(receipt,indent=2)+'\n')

        def entry(name):
            return wait_for(lambda:find(name,Atspi.Role.ENTRY),f'{name} entry',files)

        def wait_focused(name, role=None):
            def focused():
                item=find(name,role)
                return item and item.get_state_set().contains(Atspi.StateType.FOCUSED)
            wait_for(focused,f'keyboard focus on {name}',files)

        def field_text(name):
            return Atspi.Text.get_text(entry(name),0,-1)

        def until_file(name):
            wait_for(lambda:find(name),f'{name} visible in Files',files)

        def sample_scrim(before, after, win, display):
            o=output(display)['rect']
            left,top=win['x']-o['x'],win['y']-o['y']
            xs=(left+30,left+win['width']-30)
            # The floating dock can overlap both lower samples on portrait snaps.
            ys=(top+90,top+win['height']-112)
            corners=[(x,y) for x in xs for y in ys]
            values=[]
            for point in corners:
                unshaded,shaded=before.getpixel(point),after.getpixel(point)
                if sum(unshaded)-sum(shaded)<=22:
                    return None
                values.append(dict(x=point[0],y=point[1],before=unshaded,after=shaded))
            return values

        def measure(tag, display, action, field, submit, extra=()):
            view=window()['rect']
            close=control_box('Close window')
            before=capture(f'{tag}-before',display)
            open_control(action)
            wait_for(lambda:find('Cancel'),f'{tag} modal opened',files)
            for hidden in ('Backspace','Space','Enter','Downloads'):
                assert not find(hidden),(tag,hidden)
            controls={}
            for name in (field,'Cancel',submit,*extra):
                box=control_box(name,Atspi.Role.ENTRY if name==field else None)
                assert box.height==40 and box.width>0 and box.y>=52,(tag,name,box)
                assert box.x>=0 and box.x+box.width<=view['width'] and box.y+box.height<=view['height'],(tag,name,box,view)
                controls[name]=dict(x=box.x,y=box.y,width=box.width,height=box.height)
            modal_close=control_box('Close window')
            assert (modal_close.x,modal_close.y,modal_close.height)==(close.x,close.y,close.height)==(close.x,close.y,40)
            assert window()['rect']==view,(tag,view,window()['rect'])
            scrim=wait_for(lambda:sample_scrim(before,capture(f'{tag}-dialog',display),view,display),
                           f'{tag} scrim reaches all four sides',files)
            receipt['geometry'][tag]={'output':display,'window':view,'controls':controls,'scrim':scrim}
            save()

        def verify_folder_rim():
            folder=receipt['geometry']['folder-floating']
            view, field=folder['window'], folder['controls']['Folder name']
            o=output(CENTER)['rect']
            x,y=view['x']-o['x'],view['y']-o['y']
            # The folder field is inset by (16, 74) inside its fixed-lp dialog.
            with Image.open(out/f'folder-floating-before-{CENTER}.png') as frame:
                outer=top_rim_luminance(frame,x,y,view['width'])
            with Image.open(out/f'folder-floating-dialog-{CENTER}.png') as frame:
                dialog=top_rim_luminance(frame,x+field['x']-16,y+field['y']-74,field['width']+32)
            receipt['rim_luminance']={'window':outer,'folder_dialog':dialog}
            save()
            for role, tone in receipt['rim_luminance'].items():
                assert tone['highlight']-tone['groove']>=35, (role,tone)
                assert tone['highlight']-tone['fill']>=16, (role,tone)

        try:
            wait_for(lambda:window() and window()['focused'],'Files focused',files)
            until_file('Actions for Documents')
            open_control('Documents',place=True)
            until_file('Actions for other.txt')
            measure('folder-floating',CENTER,'New folder','Folder name','Create folder')
            verify_folder_rim()
            wait_focused('Folder name',Atspi.Role.ENTRY)
            assert field_text('Folder name')==''
            key(1)
            until_file('Actions for other.txt')
            filter_actions=('File type · All types','Modified · Any date','Sort by · Name','Clear filters')
            measure('search-floating',CENTER,'Search in folder','Search in folder','Apply',filter_actions)
            wait_focused('Search in folder',Atspi.Role.ENTRY)
            key(15)
            wait_focused('File type · All types')
            key(16)  # q on the focused filter must not edit the search entry.
            key(57)
            wait_focused('File type · Files only')
            assert field_text('Search in folder')=='', 'Typing on the focused filter edited the search query'
            key(15,1)
            wait_focused('Search in folder',Atspi.Role.ENTRY)
            receipt['checks']['search_filter_focus_and_text_routing']=True
            for code in (25,19,24,48,18):  # probe
                key(code)
            wait_for(lambda:field_text('Search in folder')=='probe','typed search query',files)
            key(28)
            until_file('probe.txt')
            assert not find('other.txt') and not find('probe-directory')
            receipt['checks']['search_keyboard_and_type_filter']=True
            capture('search-results',CENTER)

            open_control('Search in folder')
            open_control('Clear filters')
            assert not field_text('Search in folder')
            for code in (30,33,16,37):  # файл in the Ukrainian XKB group
                key(code,group=1)
            wait_for(lambda:field_text('Search in folder')=='файл','Unicode keys reach the query',files)
            query=entry('Search in folder')
            assert Atspi.Text.set_caret_offset(query,2)
            key(45)  # x between two multibyte characters
            wait_for(lambda:field_text('Search in folder')=='фаxйл','AT-SPI places caret by character',files)
            key(14)
            wait_for(lambda:field_text('Search in folder')=='файл','Backspace restores the query',files)
            key(28)
            until_file('файл.txt')
            assert not find('probe.txt')
            receipt['checks']['ukrainian_keyboard_search']=True
            open_control('Search in folder')
            open_control('Clear filters')
            open_control('Apply')
            until_file('probe-directory')
            receipt['checks']['reset_all_filters']=True

            measure('path-floating',CENTER,'Edit folder path','Folder path','Open folder')
            assert field_text('Folder path')=='/Documents'
            key(1)
            until_file('other.txt')
            floating=window()['rect']
            manage('maximize')
            wait_for(lambda:window()['maximized'] and window()['rect']['width']==2560,'QHD maximized Files',files)
            measure('search-maximized',CENTER,'Search in folder','Search in folder','Apply',filter_actions)
            open_control('Cancel')
            until_file('other.txt')
            measure('path-maximized',CENTER,'Edit folder path','Folder path','Open folder')
            field=control_box('Folder path',Atspi.Role.ENTRY)
            caret_events=[]
            def on_caret(event):
                if event.source.get_process_id()==files.pid and event.source.get_name()=='Folder path':
                    caret_events.append(event.detail1)
            listener=Atspi.EventListener.new(on_caret)
            event_type='object:text-caret-moved'
            assert listener.register(event_type)
            stack.callback(listener.deregister,event_type)
            view=window()['rect']
            field_left,field_middle=view['x']+field.x,view['y']+field.y+field.height//2
            click((field_left+11,field_middle))
            wait_for(lambda:Atspi.Text.get_caret_offset(entry('Folder path'))==0,'pointer places caret at start',files)
            def caret_reported(offset):
                while GLib.MainContext.default().iteration(False): pass
                return caret_events and caret_events[-1]==offset
            wait_for(lambda:caret_reported(0),'caret event for pointer at start',files)
            key(45)
            wait_for(lambda:field_text('Folder path')=='x/Documents','text inserts at clicked caret',files)
            wait_for(lambda:caret_reported(1),'caret event for insertion at start',files)
            receipt['checks']['path_caret_events']=list(caret_events)
            key(102)  # Home
            key(111)  # Delete
            wait_for(lambda:field_text('Folder path')=='/Documents','Home and Delete operate on the field',files)
            click((field_left+field.width-15,field_middle))
            wait_for(lambda:Atspi.Text.get_caret_offset(entry('Folder path'))==len('/Documents'),'pointer places caret at end',files)
            for _ in 'Documents':
                key(14)
            for code,mods in ((32,1),(24,0),(17,0),(49,0),(38,0),(24,0),(30,0),(32,0),(31,0)):
                key(code,mods)  # Downloads
            wait_for(lambda:field_text('Folder path')=='/Downloads','typed volume-relative folder path',files)
            key(28)
            until_file('downloaded.txt')
            receipt['checks']['path_keyboard_opens_actual_folder']=True
            capture('path-results',CENTER)
            manage('maximize')
            wait_for(lambda:window()['rect']==floating,'restore original Files size',files)
            for display, width in ((LEFT,540),(RIGHT,432)):
                manage('snap-right')
                manage('move',display)
                wait_for(lambda:window()['snap']=='right' and window()['output']==display and
                         window()['rect']['width']==width,'portrait Files snap',files)
                until_file('downloaded.txt')
                measure('path-snap-'+display,display,'Edit folder path','Folder path','Open folder')
                key(1)
                until_file('downloaded.txt')
            run('wlr-randr','--output',RIGHT,'--scale','1.5')
            def fits_right():
                view=window()
                o=output(RIGHT)
                box,room=view['rect'],o['rect']
                return (o['scale']==1.5 and view['output']==RIGHT and not view['snap'] and
                        box['x']>=room['x'] and box['x']+box['width']<=room['x']+room['width'])
            wait_for(fits_right,'portrait 150% floating Files',files)
            measure('search-portrait-150',RIGHT,'Search in folder','Search in folder','Apply',filter_actions)
            key(1)
            until_file('downloaded.txt')
            receipt['checks']['geometry_stable_for_all_dialogs']=True
        finally:
            save()


if __name__=='__main__':
    start_private_test()
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--stage',type=Path,required=True)
    parser.add_argument('--artifacts',type=Path,required=True)
    parser.add_argument('--gpu',action='store_true')
    args=parser.parse_args()
    args.artifacts.mkdir(parents=True,exist_ok=True)
    exercise(args.stage.resolve(),args.artifacts.resolve(),args.gpu)
    print('PASS desktop Files dialogs, fixed logical layout, keyboard, filters and path results')
