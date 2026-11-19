import asyncio, json
from playwright.async_api import async_playwright
async def main():
    async with async_playwright() as p:
        b=await p.chromium.launch(executable_path='/usr/bin/google-chrome',args=['--no-sandbox'])
        pg=await b.new_page(viewport={'width':1440,'height':860})
        errs=[]
        pg.on('pageerror',lambda e:errs.append(str(e))); pg.on('console',lambda m: errs.append(m.text) if m.type=='error' else None)
        await pg.goto('file://'+__import__("os").path.abspath("guanwei-prototype.html")+'')
        n=0
        async def c(sel):
            nonlocal n; n+=1; await pg.click(sel)
        await c('[data-a=newproj]'); await c('[data-a=d_okproj]')
        await c('[data-a=selshot]'); n+=1; await pg.select_option('[data-c=multi]','tray')
        await pg.screenshot(path='tray0.png')
        await c('[data-a=grab]')
        await c('[data-a=addtool][data-v=shape]'); await c('[data-a=fitbox]'); await c('[data-a=train]')
        await c('[data-a=selshot]'); await c('[data-a=teach]')
        await c('[data-a=addtool][data-v=circle]'); await c('[data-a=snapcircle]')
        await c('[data-a=addtool][data-v=caliper]'); await c('[data-a=snapcal]')
        await pg.screenshot(path='tray1.png')
        await c('[data-a=addtool][data-v=judge]'); await c('[data-a=autolim]')
        await c('[data-a=addtool][data-v=send]'); await c('[data-a=testplc]')
        st=await pg.evaluate("(()=>{const sh=curShot(),ev=evalShot(sh,frameOf(sh)),a=evalAll(sh,T.frames[sh.id]);return {steps:steps(sh,ev).map(x=>[x.k,!!x.done,x.hint]),verdict:a.verdict,states:a.states,items:ev.items}})()")
        print('clicks',n); print(json.dumps(st,ensure_ascii=False))
        r=await pg.evaluate("(()=>{const sh=curShot();let g=0,bb=0,pg_=0,pb=0;for(let i=0;i<40;i++){if(evalAll(sh,newTray(sh,0,0)).verdict)g++;const F=newTray(sh,1,0);const a=evalAll(sh,F);if(!a.verdict)bb++;pb+=a.states.filter(x=>x===2).length}return [g,bb,pb]})()")
        print('good trays ok/40, bad trays ng/40, bad pieces ng/240',r)
        e=await pg.evaluate("(()=>{const sh=curShot();const F=newTray(sh,0,0);F.pieces[2]=null;const a=evalAll(sh,F);sh.emptyNg=true;const b=evalAll(sh,F);sh.emptyNg=false;return [a.verdict,a.states,b.verdict,b.why]})()")
        print('empty',json.dumps(e,ensure_ascii=False))
        await pg.click('[data-a=grabbad]'); await pg.screenshot(path='tray2.png')
        # click another piece on canvas
        box=await pg.locator('#cv').bounding_box()
        q=await pg.evaluate("pockets(curShot())[4]")
        await pg.click('.row:has-text("卡尺")')
        await pg.mouse.click(box['x']+(q['x']+40*0)*box['width']/900, box['y']+(q['y']+ 30)*box['height']/580)
        print('pk',await pg.evaluate("T.pk[curShot().id]"))
        await pg.screenshot(path='tray3.png')
        await pg.click('[data-a=start]'); await pg.wait_for_timeout(4200); await pg.screenshot(path='tray4.png')
        print('stat',await pg.evaluate("JSON.stringify(T.run.stat)"))
        await pg.click('[data-a=mode][data-v=setup]'); await pg.click('[data-a=view][data-v=plc]')
        await pg.screenshot(path='tray5.png')
        print('errs',errs)
        await b.close()
asyncio.run(main())
