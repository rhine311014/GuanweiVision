import asyncio, json
from playwright.async_api import async_playwright
async def main():
    async with async_playwright() as p:
        b=await p.chromium.launch(executable_path='/usr/bin/google-chrome',args=['--no-sandbox'])
        pg=await b.new_page(viewport={'width':1440,'height':860})
        errs=[]
        pg.on('pageerror',lambda e:errs.append(str(e))); pg.on('console',lambda m: errs.append(m.text) if m.type=='error' else None)
        await pg.goto('file://'+__import__("os").path.abspath("guanwei-prototype.html")+'')
        clicks=0
        async def c(sel):
            nonlocal clicks; clicks+=1; await pg.click(sel)
        await c('[data-a=newproj]'); await c('[data-a=d_okproj]')
        await c('[data-a=grab]')
        await c('[data-a=addtool][data-v=shape]'); await c('[data-a=fitbox]'); await c('[data-a=train]')
        await c('[data-a=addtool][data-v=circle]'); await c('[data-a=snapcircle]')
        await c('[data-a=addtool][data-v=caliper]'); await c('[data-a=snapcal]')
        await c('[data-a=addtool][data-v=judge]'); await c('[data-a=autolim]')
        await c('[data-a=addtool][data-v=send]'); await c('[data-a=testplc]')
        st=await pg.evaluate("(()=>{const sh=curShot(),ev=evalShot(sh,frameOf(sh));return {steps:steps(sh,ev).map(x=>[x.k,!!x.done,x.hint]),verdict:ev.verdict,items:ev.items}})()")
        print('clicks',clicks); print(json.dumps(st,ensure_ascii=False))
        # several grabs: verdict stable on good parts, NG on bad
        r=await pg.evaluate("(()=>{const sh=curShot();let g=0,b=0;for(let i=0;i<40;i++){if(evalShot(sh,newFrame(false)).verdict)g++;if(!evalShot(sh,newFrame(true)).verdict)b++}return [g,b]})()")
        print('good ok /40, bad ng /40',r)
        # drag caliper away -> fail, undo -> ok
        await pg.click('.row:has-text("卡尺")')
        box=await pg.locator('#cv').bounding_box()
        g=await pg.evaluate("(()=>{const sh=curShot(),ev=evalShot(sh,frameOf(sh));const t=curTool();const g=geom(t,ev.pose);return [g.x,g.y]})()")
        sx=box['x']+g[0]*box['width']/900; sy=box['y']+g[1]*box['height']/580
        await pg.mouse.move(sx,sy); await pg.mouse.down(); await pg.mouse.move(sx+150,sy+40,steps=5); await pg.mouse.up()
        v1=await pg.evaluate("evalShot(curShot(),frameOf(curShot())).verdict")
        await pg.keyboard.press('Control+z')
        v2=await pg.evaluate("evalShot(curShot(),frameOf(curShot())).verdict")
        print('after drag',v1,'after undo',v2)
        # undo all then redo all consistency
        s1=await pg.evaluate("JSON.stringify(S)")
        n=await pg.evaluate("U.length")
        for i in range(n): await pg.keyboard.press('Control+z')
        empty=await pg.evaluate("S.proj")
        for i in range(n): await pg.keyboard.press('Control+y')
        s2=await pg.evaluate("JSON.stringify(S)")
        print('undo-all proj',empty,'redo equal',s1==s2)
        # new recipe
        await pg.select_option('[data-c=recipe]','new'); await pg.click('[data-a=d_okrcp]'); await pg.click('[data-a=grab]')
        st=await pg.evaluate("(()=>{const sh=curShot(),ev=evalShot(sh,frameOf(sh));return steps(sh,ev).map(x=>[x.k,!!x.done,x.hint])})()")
        print('new recipe',json.dumps(st,ensure_ascii=False))
        await pg.screenshot(path='rcp.png')
        await pg.select_option('[data-c=recipe]','0'); await pg.click('[data-a=grab]')
        print('back', await pg.evaluate("evalShot(curShot(),frameOf(curShot())).verdict"))
        await pg.click('.row:has-text("卡尺")'); await pg.screenshot(path='setup.png')
        await pg.click('[data-a=start]'); await pg.wait_for_timeout(4200); await pg.screenshot(path='run.png')
        print('stat',await pg.evaluate("JSON.stringify(T.run.stat)"))
        await pg.set_viewport_size({'width':1024,'height':700}); await pg.click('[data-a=mode][data-v=setup]')
        ov=await pg.evaluate("[document.documentElement.scrollWidth>innerWidth, document.querySelector('.top').scrollWidth>document.querySelector('.top').clientWidth]")
        print('overflow',ov,'errs',errs)
        await b.close()
asyncio.run(main())
