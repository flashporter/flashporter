// 2026-12-24, Waterlollies: a scene's clip that is as long as its stay on the timeline is taken away at its last frame. Nothing held
// it, but the next frame came before the collector: it began again off the stage and made its children anew, among them a swarm of
// particles whose Timer then kept it alive to the end of the film, 45 ms in every frame. It waits at its last frame until a
// collection has shown that something holds it. One that is held goes on after that, and without a collection after a long while.
package
{
	import flash.display.MovieClip;
	import flash.display.Sprite;
	import flash.display.Stage;
	import flash.events.Event;

	public class T_ClipLetGo
	{
		private static var began:int = 0;
		private static var held:MovieClip;

		private static function scene():MovieClip
		{
			var c:MovieClip = new MovieClip();
			c.setSwfTimeline(4, [], [], function(f:int):void { if (f == 1 && (held == null || c == held)) began++; });
			return c;
		}

		private static var grew:int = 0;
		private static function plant(name:int):MovieClip
		{
			var c:MovieClip = scene(), s:Sprite = new Sprite(), leaves:Array = [], at:int = 0;
			for (var k:int = 0; k < 7; k++)
				leaves.push(s.addChild(new Sprite()));
			c.addChild(s);
			s.addEventListener(Event.ENTER_FRAME, function(e:Event):void {
				grew++;
				NativeWeak.globals(true)["leaf" + name] = leaves[at++ % 7];
			});
			return c;
		}

		private static function frames(stage:Stage, n:int):void
		{
			for (var i:int = 0; i < n; i++)
				stage.enterFrame();
		}

		private static function takeAway(stage:Stage):void
		{
			while (stage.numChildren > 0) {
				MovieClip.timelineLetsGo(stage.getChildAt(0));
				stage.removeChildAt(0);
			}
		}

		private static function played(stage:Stage):void
		{
			for (var i:int = 0; i < 40; i++) {
				stage.addChild(scene());
				if (i % 5 == 4) {
					frames(stage, 3); // at the last frame
					takeAway(stage);
					frames(stage, 1);
				}
			}
		}

		public static function run():void
		{
			var stage:Stage = new Stage();
			played(stage);
			// (a few may be held by a pointer left on the C stack when a collection ran: T_ClipOffStageDead. 2026-12-31: one of every five was
			// held by advanceAll itself: by a collection while it took them off its list, and in the web build by the pointers that its look
			// at the clips off the stage left on the C stack in every frame)
			trace("began again after they were taken away:", began > 45 ? began - 40 : "none");

			held = scene();
			stage.addChild(held);
			frames(stage, 3);
			takeAway(stage);
			began = 0;
			frames(stage, 2);
			NativeGc.markBegin();
			frames(stage, 2);
			NativeGc.markEnd();
			NativeGc.markBegin();
			NativeGc.markEnd();
			frames(stage, 2);
			trace("held, after a collection:", began > 0);

			held = scene();
			stage.addChild(held);
			frames(stage, 3);
			takeAway(stage);
			began = 0;
			// 2026-12-25: no collection came in 60 frames of a quiet part of the film, and the dead scene began again after all, once in
			// six plays: it asks for one now, and waits longer
			var before:int = NativeWeak.collections();
			frames(stage, 80);
			// (under collector stress they come without being asked for)
			trace("held, not known yet, waits and asks:", began == 0 && NativeGc.asked() || NativeWeak.collections() > before);
			frames(stage, 700);
			trace("held, without a collection:", began > 0);

			// 2026-12-25: a scene with frame scripts was still held after ten collections (in two of eight plays in Azahar), began
			// again and left two Timers for the rest of the film. One that is back on the stage begins again
			held = scene();
			held.addFrameScript(1, function():void {});
			stage.addChild(held);
			frames(stage, 3);
			takeAway(stage);
			began = 0;
			for (var i:int = 0; i < 3; i++) {
				NativeGc.markBegin();
				NativeGc.markEnd();
				frames(stage, 300);
			}
			trace("with frame scripts, held:", began);
			stage.addChild(held);
			frames(stage, 5);
			trace("on the stage again:", began > 0);
			takeAway(stage);

			// 2026-12-25: a handler in the scene writes its own child to a name nobody declared, in every frame, and that held the scene
			// (the plants of Waterlollies): it is collected. One that the program holds too is not, and the name keeps its value
			held = null;
			for (i = 0; i < 12; i++)
				stage.addChild(plant(i));
			frames(stage, 3);
			takeAway(stage);
			for (i = 0; i < 30; i++) {
				frames(stage, 30);
				NativeGc.globalsAside();
			}
			// (a few may be held by a pointer left on the C stack, as above)
			grew = 0;
			frames(stage, 10);
			trace("held by its own undeclared name:", grew > 40 ? grew : "no");
			held = plant(20);
			stage.addChild(held);
			frames(stage, 3);
			takeAway(stage);
			for (i = 0; i < 30; i++) {
				frames(stage, 30);
				NativeGc.globalsAside();
			}
			// (its handler waits while a marking that has not reached it goes on (DisplayObject.broadcast). These frames are quiet: a step
			// at every 97th allocation, [nursery+marking], can take more than 40 of them to the end of a marking)
			grew = 0;
			var each:Array = [];
			for (i = 0; i < 1000 && grew < 10; i++) {
				frames(stage, 1);
				each.push(grew);
			}
			trace("DIAG frames", i, each.join(" "));
			trace("held by the program as well:", grew >= 10, NativeWeak.globals()["leaf20"] != null);

			// taken away by the code: it plays on at once, as before
			held = scene();
			stage.addChild(held);
			frames(stage, 3);
			stage.removeChild(held);
			began = 0;
			frames(stage, 2);
			trace("removed by the code:", began);
		}
	}
}
