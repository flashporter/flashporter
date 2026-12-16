package
{
	import flash.display.Sprite;
	import flash.events.Event;

	// DisplayObjectContainer.removeChildren (audit RUFFLE_COMPARISON_2026-11-27 RF-09): with the default endIndex a
	// beginIndex past the last child removes nothing, and the children to remove are taken before any REMOVED
	// listener runs. The library threw RangeError #2006 in both cases.
	public class T_RemoveChildrenRange
	{
		public static function run():void
		{
			var box:Sprite = new Sprite();
			var a:Sprite = new Sprite(), b:Sprite = new Sprite(), c:Sprite = new Sprite(), d:Sprite = new Sprite();
			a.name = "a";
			b.name = "b";
			c.name = "c";
			d.name = "d";
			box.addChild(a);
			box.addChild(b);
			box.addChild(c);
			try {
				box.removeChildren(5);
				trace("past the end", box.numChildren);
			} catch (e:Error) {
				trace("past the end", e.errorID);
			}
			try {
				box.removeChildren(1, 5);
				trace("explicit end", box.numChildren);
			} catch (e2:Error) {
				trace("explicit end", e2.errorID);
			}
			try {
				box.removeChildren(-1);
				trace("before the start", box.numChildren);
			} catch (e4:Error) {
				trace("before the start", e4.errorID);
			}
			box.addChild(d);
			d.addEventListener(Event.REMOVED, function(e:Event):void {
				if (a.parent == box)
					box.removeChild(a);
			});
			try {
				box.removeChildren(1);
				trace("listener", box.numChildren, a.parent == null, b.parent == null, c.parent == null, d.parent == null);
			} catch (e3:Error) {
				trace("listener", e3.errorID, box.numChildren);
			}
		}
	}
}
