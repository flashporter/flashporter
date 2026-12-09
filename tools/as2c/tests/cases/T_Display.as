package
{
	import flash.display.MovieClip;
	import flash.display.Sprite;
	import flash.display.Stage;
	import flash.events.Event;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	// flash.display written in AS3 (tools/as2c/lib/flash/display). Expected values: the Flash Player
	// rules (ADDED bubbles and goes through the capture phase; ADDED_TO_STAGE to the child and every
	// descendant; REMOVED / REMOVED_FROM_STAGE while still in the list; transforms scale, rotate,
	// move; width in the parent's space; the error numbers of DisplayObjectContainer).
	public class T_Display
	{
		public static var log:Array = [];

		public static function run():void
		{
			var stage:Stage = new Stage(400, 240);
			var root:Sprite = new Sprite();
			root.name = "root";
			var a:DispBox = new DispBox(10, 20);
			a.name = "a";
			var b:DispBox = new DispBox(5, 5);
			b.name = "b";
			stage.addEventListener(Event.ADDED, function(e:Event):void { log.push("cap:" + e.target.name + ":" + e.eventPhase); }, true);
			root.addEventListener(Event.ADDED, function(e:Event):void { log.push("bub:" + e.target.name + "@" + e.currentTarget.name + ":" + e.eventPhase); });
			a.addEventListener(Event.ADDED_TO_STAGE, function(e:Event):void { log.push("ats:a"); });
			b.addEventListener(Event.ADDED_TO_STAGE, function(e:Event):void { log.push("ats:b"); });
			root.addChild(a);
			a.addChild(b);
			trace(log, root.numChildren, a.parent == root, b.stage);
			log = [];
			stage.addChild(root);
			trace(log);

			root.x = 100;
			root.y = 50;
			a.x = 10;
			a.y = 10;
			a.scaleX = 2;
			b.x = 3;
			b.y = 4;
			var p:Point = b.localToGlobal(new Point(1, 1));
			trace(p.x, p.y);
			p = b.globalToLocal(new Point(118, 65));
			trace(p.x, p.y);
			trace(a.width, a.height, root.width, root.height);
			var r:Rectangle = root.getBounds(root);
			trace(r.x, r.y, r.width, r.height);
			a.width = 40;
			trace(a.scaleX, a.width);
			a.rotation = 270;
			trace(a.rotation);
			a.rotation = -190;
			trace(a.rotation);
			a.rotation = 0;
			trace(a.hitTestPoint(115, 70), a.hitTestPoint(151, 70), a.hitTestObject(b), a.hitTestObject(new DispBox(1, 1)));

			var c:DispBox = new DispBox(1, 1);
			c.name = "c";
			root.addChild(c);
			root.setChildIndex(c, 0);
			trace(root.getChildIndex(a), root.getChildAt(0).name, root.numChildren);
			root.swapChildren(a, c);
			trace(root.getChildAt(0).name);
			root.addChild(a);
			trace(root.getChildAt(1).name, root.numChildren);
			trace(root.contains(b), b.contains(root), root.contains(root), root.getChildByName("c") == c, root.getChildByName("zz"));
			trace(b.stage == stage, b.root == root, new Sprite().stage, new Sprite().root, stage.stage == stage);
			trace(new Sprite().name.indexOf("instance"));

			try { root.addChild(root); } catch (e1:ArgumentError) { trace(e1.errorID); }
			try { b.addChild(root); } catch (e2:ArgumentError) { trace(e2.errorID); }
			try { root.removeChild(b); } catch (e3:ArgumentError) { trace(e3.errorID, e3.message); }
			try { root.getChildAt(5); } catch (e4:RangeError) { trace(e4.errorID); }

			log = [];
			b.addEventListener(Event.REMOVED_FROM_STAGE, function(e:Event):void { log.push("rfs:b:" + (b.stage == stage)); });
			a.addEventListener(Event.REMOVED, function(e:Event):void { log.push("rem:" + e.target.name + "@a:" + e.eventPhase); });
			root.removeChild(a);
			trace(log, a.stage, b.stage == null, a.parent, root.numChildren);

			log = [];
			stage.addEventListener(Event.ENTER_FRAME, function(e:Event):void { log.push("ef:stage"); });
			root.addEventListener(Event.ENTER_FRAME, function(e:Event):void { log.push("ef:root"); });
			c.addEventListener(Event.ENTER_FRAME, function(e:Event):void { log.push("ef:c"); });
			a.addEventListener(Event.ENTER_FRAME, function(e:Event):void { log.push("ef:a"); });
			stage.enterFrame();
			trace(log);

			log = [];
			stage.addEventListener("ping", function(e:Event):void { log.push("cap"); e.stopPropagation(); }, true);
			stage.addEventListener("ping", function(e:Event):void { log.push("cap2"); }, true);
			c.addEventListener("ping", function(e:Event):void { log.push("c"); });
			c.dispatchEvent(new Event("ping", true));
			trace(log, c.willTrigger("ping"), new Sprite().willTrigger("ping"));
			// the class the AVM1 line reaches by name (as3/avm1.c)
			var clip:MovieClip = new MovieClip();
			clip.x = 5;
			trace(clip.x);
		}
	}
}
