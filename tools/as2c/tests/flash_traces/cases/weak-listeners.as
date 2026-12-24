// Weak listeners (addEventListener's useWeakReference) and what they hold.
// Four panels, each taken off the display list as soon as it is put on and
// referred to by nothing else, listen for ENTER_FRAME on themselves: with a
// method of their own or a closure, strongly or weakly. A strong listener
// holds its panel through the frame's broadcast, ticking on; a weak one
// holds neither its function nor its panel, which ticks until the
// collector runs at System.gc and then stops. Beside them, on objects the
// script keeps: a listener added twice, once strong and once weak, stays as
// it was first added; a weak one removed is gone; a weak closure stops
// once collected, while a weak method of an object still alive goes on.
// Flash says which counts stop and where.
package
{
	import flash.display.Sprite;
	import flash.events.Event;
	import flash.system.System;

	public class Main extends Sprite
	{
		public static var counts:Object = {};

		private static const KINDS:Array = ["strongMethod", "weakMethod", "weakClosure", "strongClosure"];

		private var _frames:int = 0;
		private var _strongThenWeak:Sprite = new Sprite();
		private var _weakThenStrong:Sprite = new Sprite();
		private var _removed:Sprite = new Sprite();
		private var _held:Sprite = new Sprite();

		public function Main()
		{
			const names:Array = KINDS.concat(["strongThenWeak", "weakThenStrong", "removed", "heldClosure", "heldMethod"]);
			for (var i:int = 0; i < names.length; i++)
			{
				counts[names[i]] = 0;
			}

			for (var j:int = 0; j < KINDS.length; j++)
			{
				const panel:Panel = new Panel(KINDS[j]);
				addChild(panel);
				removeChild(panel);
			}

			var f:Function = function(e:Event):void
			{
				counts.strongThenWeak++;
			};
			_strongThenWeak.addEventListener(Event.ENTER_FRAME, f);
			_strongThenWeak.addEventListener(Event.ENTER_FRAME, f, false, 0, true);
			f = null;
			var g:Function = function(e:Event):void
			{
				counts.weakThenStrong++;
			};
			_weakThenStrong.addEventListener(Event.ENTER_FRAME, g, false, 0, true);
			_weakThenStrong.addEventListener(Event.ENTER_FRAME, g, false, 5, false);
			g = null;
			const h:Function = function(e:Event):void
			{
				counts.removed++;
			};
			_removed.addEventListener(Event.ENTER_FRAME, h, false, 0, true);
			trace("weak listener", _removed.hasEventListener(Event.ENTER_FRAME), _removed.willTrigger(Event.ENTER_FRAME));
			_removed.removeEventListener(Event.ENTER_FRAME, h);
			trace("weak listener removed", _removed.hasEventListener(Event.ENTER_FRAME), _removed.willTrigger(Event.ENTER_FRAME));
			_held.addEventListener(Event.ENTER_FRAME, function(e:Event):void
				{
					counts.heldClosure++;
				}, false, 0, true);
			_held.addEventListener(Event.ENTER_FRAME, heldMethod, false, 0, true);
			addChild(_held);
			addEventListener(Event.ENTER_FRAME, frame);
		}

		private function heldMethod(e:Event):void
		{
			counts.heldMethod++;
		}

		private function frame(e:Event):void
		{
			_frames++;
			if (_frames == 10)
			{
				System.gc();
				System.gc();
			}

			if (_frames == 5 || _frames == 15 || _frames == 30)
			{
				const line:Array = [_frames];
				for (var name:String in counts)
				{
					line.push(name + " " + counts[name]);
				}

				trace(line.sort().join(", "));
			}
		}
	}
}

import flash.display.Shape;
import flash.display.Sprite;
import flash.events.Event;

class Panel extends Sprite
{
	private var _kind:String;

	public function Panel(kind:String)
	{
		_kind = kind;
		for (var i:int = 0; i < 20; i++)
		{
			const s:Shape = new Shape();
			s.graphics.beginFill(0xff0000);
			s.graphics.drawRect(i, i, 10, 10);
			addChild(s);
		}

		switch (kind)
		{
			case "strongMethod":
				addEventListener(Event.ENTER_FRAME, tick);
				break;
			case "weakMethod":
				addEventListener(Event.ENTER_FRAME, tick, false, 0, true);
				break;
			case "weakClosure":
				addEventListener(Event.ENTER_FRAME, function(e:Event):void
					{
						Main.counts[kind]++;
					}, false, 0, true);
				break;
			case "strongClosure":
				addEventListener(Event.ENTER_FRAME, function(e:Event):void
					{
						Main.counts[kind]++;
					});
				break;
		}
	}

	private function tick(e:Event):void
	{
		Main.counts[_kind]++;
	}
}
