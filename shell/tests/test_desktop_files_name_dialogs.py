#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise real desktop Files New text file, Rename and its paginated review."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import select
import subprocess
import time

from PIL import Image
from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import VirtualPointer, wait_for

OUTPUT = 'HEADLESS-1'
FILES = 'org.dodaskot.MainlineShell.Files'


def exercise(stage, out, portrait):
    import gi
    gi.require_version('Atspi', '2.0')
    from gi.repository import Atspi, GLib

    runtime = Path(os.environ['XDG_RUNTIME_DIR'])
    home = runtime/'home'
    config = Path(os.environ['XDG_CONFIG_HOME'])
    (config/'mainline-shell').mkdir(mode=0o700,parents=True)
    (config/'mainline-shell/settings.json').write_text('{"language":0,"theme":"daylight","animation":5,"effects":1}')
    (config/'mainline-shell/desktop.json').write_text('{"panel_defaults":{"height":38,"dock_mode":"always"}}')
    (config/'user-dirs.dirs').write_text('XDG_DOCUMENTS_DIR="$HOME/Documents"\n')
    documents = home/'Documents'
    documents.mkdir(parents=True)
    source = documents/'source.txt'
    existing = documents/'occupied.txt'
    draft = documents/'draft.txt'
    renamed = documents/'renamed.txt'
    long_source = documents/('w'*185+'-Файл-source-END.txt')
    long_destination = documents/('m'*184+'-Тека-destination-END.txt')
    source.write_text('Source fixture\n')
    existing.write_text('Unrelated existing fixture\n')
    long_source.write_text('Long UTF-8 path fixture\n')
    lib = stage/'lib/mainline-shell'
    control = lib/'mainline-desktop-control'
    env = dict(os.environ, HOME=str(home), MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT='1', MAINLINE_SHELL_DESKTOP='1',
               MAINLINE_SHELL_GPU='0', WLR_HEADLESS_OUTPUTS='1', GDK_BACKEND='wayland', GTK_USE_PORTAL='0',
               DBUS_SYSTEM_BUS_ADDRESS=f'unix:path={runtime}/absent-system', XKB_DEFAULT_LAYOUT='us')
    env.pop('MAINLINE_SHELL_SESSION_PROFILE',None)
    subprocess.run(['gdbus','call','--session','--dest','org.a11y.Bus','--object-path','/org/a11y/bus',
                    '--method','org.freedesktop.DBus.Properties.Set','org.a11y.Status','IsEnabled','<true>'],
                   env=env,capture_output=True,check=True,timeout=4)
    Atspi.init(); registry=Atspi.get_desktop(0)
    receipt={'stage':str(stage),'portrait':portrait,'geometry':{},'checks':{}}
    with ExitStack() as stack:
        compositor=stack.enter_context(process([lib/'mainline-compositor','--headless-test'],env,out/'compositor.log'))
        env['WAYLAND_DISPLAY']=wait_for(lambda:next((p.name for p in runtime.glob('wayland-*') if p.is_socket()),None),
                                        'private Wayland',compositor)
        def run(*cmd): return subprocess.check_output(cmd,env=env,timeout=6)
        def state(): return json.loads(run(control,'state'))
        def window(app=FILES): return next((w for w in state()['windows'] if w['app']==app and w['rect']['width']),None)
        def manage(action,*args): return run(control,'window',str(window()['id']),action,*args)
        mode,transform,scale=('1920x1080','90','1.25') if portrait else ('2560x1440','normal','1')
        run('wlr-randr','--output',OUTPUT,'--custom-mode',mode+'@60Hz',
            '--transform',transform,'--scale',scale,'--pos','0,0')
        shell=stack.enter_context(process([lib/'native-session-start'],dict(env,WAYLAND_DEBUG='client'),out/'chrome-wayland.log'))
        def chrome_painted():
            path=out/'desktop-ready.png'
            run('grim','-s','1','-l','1','-o',OUTPUT,path)
            with Image.open(path) as frame:
                top, body, dock=(frame.getpixel((frame.width//2,y))[:3]
                                 for y in (10,frame.height//2,frame.height-22))
                return max(top)>30 and max(body)>10 and max(dock)>30
        wait_for(chrome_painted,'native wallpaper and panels',shell)
        run(control,'focus-output',OUTPUT)
        files=stack.enter_context(process([stage/'bin/mainline-shell','--desktop-page','files'],
                                          dict(env,MAINLINE_SHELL_SIZE='740x720' if portrait else '1160x720',WAYLAND_DEBUG='client'),out/'files-wayland.log'))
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

        def keyboard_send(token):
            keyboard.stdin.write(token+'\n')
            keyboard.stdin.flush()
            assert select.select([keyboard.stdout],[],[],4)[0] and keyboard.stdout.readline().strip()=='ok'

        def key(code,hold=0):
            keyboard_send(f'k {code} 1')
            if hold:
                time.sleep(hold)
            keyboard_send(f'k {code} 0')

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
            path=out/f'{tag}.png'
            run('grim','-s','1','-l','1','-o',display,path)

        def entry(name):
            return wait_for(lambda:find(name,Atspi.Role.ENTRY),f'{name} entry',files)

        def field_text(name):
            return Atspi.Text.get_text(entry(name),0,-1)

        def until_file(name):
            wait_for(lambda:find(name),f'{name} visible in Files',files)


        def page(title):
            return wait_for(lambda:find(title,Atspi.Role.FRAME),title,files)

        def put(value):
            field = entry('NEW PATH')
            assert Atspi.EditableText.set_text_contents(field,value)

        def enabled(name):
            item=wait_for(lambda:find(name),name,files)
            return item.get_state_set().contains(Atspi.StateType.SENSITIVE)

        def wait_enabled(name, expected):
            wait_for(lambda:enabled(name)==expected,f'{name} enabled={expected}',files)

        def open_new():
            open_control('Folder actions')
            open_control('New text file')
            return page('New text file')

        def measure(name,submit):
            rect=window()['rect']
            controls={}
            for label,role in (('NEW PATH',Atspi.Role.ENTRY),('Cancel',None),(submit,None)):
                box=control_box(label,role)
                assert box.height==40 and box.width>0 and box.y>=52,(name,label,box)
                assert 0<=box.x<box.x+box.width<=rect['width'] and box.y+box.height<=rect['height'],(name,label,box,rect)
                controls[label]=dict(x=box.x,y=box.y,width=box.width,height=box.height)
            assert not any(find(label) for label in ('Backspace','Space','Enter','Downloads'))
            receipt['geometry'][name]={'window':rect,'controls':controls}
            capture(name,OUTPUT)
            save_receipt()

        def save_receipt():
            (out/'receipt.json').write_text(json.dumps(receipt,indent=2)+'\n')

        def choose_rename(name='source.txt'):
            open_control(f'Actions for {name}')
            open_control('Properties')
            open_control('Rename')
            return page('Rename')

        def review():
            item=wait_for(lambda:find('Hold 1 second to confirm'),'existing review hold',files)
            assert item.get_action_iface().get_n_actions()==0

        def review_page(number):
            dialog=page('Rename')
            prefix=f'Path {number} / '
            description=wait_for(lambda:dialog.get_description() if dialog.get_description().startswith(prefix) else None,
                                 f'current review page {number}',files)
            assert f'PATH: /Documents/{long_source.name}' in description
            assert f'DESTINATION: /Documents/{long_destination.name}' in description
            return int(description.splitlines()[0].removeprefix(prefix))

        def measure_review(name):
            rect=window()['rect']
            controls={}
            for label in ('Cancel','Previous','Next','Hold 1 second to confirm'):
                box=control_box(label)
                assert box.height==40 and box.width>0 and box.y>=52,(name,label,box)
                assert 0<=box.x<box.x+box.width<=rect['width'] and box.y+box.height<=rect['height'],(name,label,box,rect)
                controls[label]=dict(x=box.x,y=box.y,width=box.width,height=box.height)
            assert not any(find(label) for label in ('NEW PATH','Downloads','Backspace'))
            receipt['geometry'][name]={'window':rect,'controls':controls}
            capture(name,OUTPUT)
            return controls

        def hold_review():
            name='Hold 1 second to confirm'
            for _ in range(10):
                item=wait_for(lambda:find(name),name,files)
                if item.get_state_set().contains(Atspi.StateType.FOCUSED):
                    break
                key(108)  # Down cycles the existing review controls.
                time.sleep(.16)
            else:
                raise AssertionError('The existing review hold could not receive keyboard focus')
            key(28,hold=.56)
            time.sleep(.20)
            capture('review-after-short-key',OUTPUT)
            assert find(name),'early Enter left the review page'

        def pointer_review_hold(seconds):
            box=control_box('Hold 1 second to confirm')
            rect=window()['rect']
            move(rect['x']+box.x+box.width//2,rect['y']+box.y+box.height//2)
            time.sleep(.12)
            pointer.send('press')
            time.sleep(seconds)
            pointer.send('release')

        try:
            wait_for(lambda:window() and window()['focused'],'Files focused',files)
            until_file('Actions for Documents')
            open_control('Documents',place=True)
            until_file('source.txt')
            dialog=open_new()
            assert field_text('NEW PATH')=='/Documents/new.txt'
            assert '/Documents' in dialog.get_description()
            measure('new-text-floating','Write text')
            put('/Documents/../wrong.txt')
            wait_enabled('Write text',False)
            assert "'..'" in dialog.get_description()
            key(28)
            assert page('New text file') and not (home/'wrong.txt').exists()
            put('')
            wait_enabled('Write text',False)
            put('/Documents/draft.txt')
            wait_enabled('Write text',True)
            key(28)
            until_file('Save')
            assert not draft.exists(),'opening the editor wrote a file before Save'
            for code in (49,24,20,18):  # note
                key(code)
            open_control('Save')
            review()
            pointer_review_hold(.56)
            assert not draft.exists()
            pointer_review_hold(1.10)
            wait_for(lambda:draft.is_file() and draft.read_text()=='note','actual saved new text',files)
            receipt['checks']['new_text_preserves_path_and_defers_file_creation']=True
            # The save is followed by a real file read before the reader accepts Back.
            until_file('Edit text')
            key(1)
            until_file('Actions for draft.txt')  # Await the refreshed, sorted listing before measuring row bounds.
            until_file('Actions for source.txt')

            dialog=choose_rename()
            capture('rename-opened',OUTPUT)
            initial_path=field_text('NEW PATH')
            assert initial_path=='/Documents/source.txt',(initial_path,dialog.get_description())
            assert '/Documents/source.txt' in dialog.get_description()
            measure('rename-floating','Review')
            open_control('Cancel')
            until_file('Permissions')
            assert not find('NEW PATH') and source.exists()
            receipt['checks']['rename_cancel_returns_to_properties']=True
            open_control('Rename')
            page('Rename')
            floating=window()['rect']
            manage('maximize')
            output=state()['outputs'][0]['rect']
            wait_for(lambda:window()['maximized'] and window()['rect']['width']==output['width'],
                     'committed maximized Files',files)
            def centered_entry():
                box=control_box('NEW PATH',Atspi.Role.ENTRY)
                return abs(box.x*2+box.width-output['width'])<=2
            wait_for(centered_entry,'reflowed dialog entry on maximized Files',files)
            measure('rename-maximized','Review')
            put('/Documents/..')
            wait_enabled('Review',False)
            assert source.exists()
            put('/Documents/occupied.txt')
            wait_enabled('Review',True)
            key(28)
            review()
            capture('rename-existing-review',OUTPUT)
            hold_review()
            assert source.read_text()=='Source fixture\n' and existing.read_text()=='Unrelated existing fixture\n'
            key(28,hold=1.10)
            until_file('Back to files')
            assert source.read_text()=='Source fixture\n' and existing.read_text()=='Unrelated existing fixture\n'
            capture('rename-existing-refused',OUTPUT)
            open_control('Back to files')
            page('Rename')
            receipt['checks']['first_pointer_click_after_keyboard_collision_hold']=True
            receipt['checks']['rename_existing_no_overwrite']=True
            assert field_text('NEW PATH')=='/Documents/occupied.txt'
            put('/Documents/renamed.txt')
            wait_enabled('Review',True)
            key(28)
            review()
            hold_review()
            assert source.exists() and not renamed.exists()
            key(28,hold=1.10)
            wait_for(lambda:renamed.is_file() and not source.exists(),'real atomic rename within test fixture',files)
            assert renamed.read_text()=='Source fixture\n' and existing.read_text()=='Unrelated existing fixture\n'
            manage('maximize')
            wait_for(lambda:window()['rect']==floating,'restore Files floating size',files)
            receipt['checks']['rename_requires_review_and_existing_hold']=True
            receipt['observed_hold_seconds']={'rejected':.56,'accepted':1.10}

            until_file(f'Actions for {long_source.name}')
            choose_rename(long_source.name)
            assert field_text('NEW PATH')==f'/Documents/{long_source.name}'
            put(f'/Documents/{long_destination.name}')
            wait_enabled('Review',True)
            key(28)
            review()
            pages=review_page(1)
            assert pages>=2,pages
            floating_controls=measure_review('long-review-page-1-floating')
            wait_enabled('Previous',False)
            wait_enabled('Hold 1 second to confirm',False)
            pointer_review_hold(1.10)
            assert review_page(1)==pages and long_source.is_file() and not long_destination.exists()
            open_control('Next')
            assert review_page(2)==pages
            manage('maximize')
            wait_for(lambda:window()['maximized'],'maximized long-path review',files)
            def reflowed_review():
                box=control_box('Cancel')
                return box.x>floating_controls['Cancel']['x']+8
            wait_for(reflowed_review,'committed centering of modal after maximize',files)
            assert review_page(2)==pages
            maximized_controls=measure_review('long-review-page-2-maximized')
            assert {k:v['width'] for k,v in floating_controls.items()}=={k:v['width'] for k,v in maximized_controls.items()}
            open_control('Previous')
            assert review_page(1)==pages
            wait_enabled('Hold 1 second to confirm',False)
            for number in range(2,pages+1):
                open_control('Next')
                assert review_page(number)==pages
                wait_enabled('Hold 1 second to confirm',number==pages)
            wait_enabled('Next',False)
            measure_review('long-review-last-page-maximized')
            hold_review()
            assert not long_destination.exists()
            key(28,hold=1.10)
            wait_for(lambda:long_destination.is_file() and not long_source.exists(),'atomic rename after all path pages',files)
            assert long_destination.read_text()=='Long UTF-8 path fixture\n'
            receipt['checks']['long_literal_paths_paginated_and_gated']=pages
        finally:
            save_receipt()


if __name__=='__main__':
    start_private_test()
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--stage',type=Path,required=True)
    parser.add_argument('--artifacts',type=Path,required=True)
    parser.add_argument('--portrait',action='store_true')
    args=parser.parse_args()
    args.artifacts.mkdir(parents=True,exist_ok=True)
    exercise(args.stage.resolve(),args.artifacts.resolve(),args.portrait)
    print('PASS desktop Files New text and Rename prompts and preserved review')
