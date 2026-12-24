package
{
	import flash.display.*;
	import flash.events.Event;
	import flash.geom.*;
	import flash.text.TextSnapshot;
	public class SnapshotSelection extends Sprite
	{
		public function SnapshotSelection()
		{
			addEventListener(Event.ENTER_FRAME, read);
		}
		private function read(e:Event):void
		{
			removeEventListener(Event.ENTER_FRAME, read);
			var a:TextSnapshot = textSnapshot;
			var b:TextSnapshot = textSnapshot;
			function selected(label:String, s:TextSnapshot):void
			{
				var bits:String = "";
				var rr:Array = s.getTextRunInfo(0, 20);
				for (var i:int = 0; i < s.charCount; i++)
					bits += s.getSelected(i, i) ? "1" : "0";
				var flags:String = "";
				for each (var r:Object in rr)
					flags += r.selected ? "1" : "0";
				trace(label, bits, flags, JSON.stringify(s.getSelectedText()), JSON.stringify(s.getSelectedText(true)));
			}
			for each (var probe:Array in [[1, 1], [1, 2], [2, 1], [-1, -1], [9, 9], [99, 100], [8, 9], [0, 9], [0, 1], [1, 3], [2, 5], [2, 6], [1, 6]])
			{
				a.setSelected(0, 20, false);
				a.setSelected(probe[0], probe[1], true);
				selected("probe " + probe, a);
			}
			a.setSelected(0, 20, false);
			a.setSelected(1, 5, true);
			selected("a", a);
			selected("b", b);
			b.setSelected(3, 3, false);
			selected("b one clear", b);
			selected("a observes", a);
			for each (var p:Array in [[0, 0], [1, 1], [1, 2], [5, 5], [2, 1], [-1, 0], [99, 99]])
				trace("any", p, a.getSelected(p[0], p[1]));
			a.setSelectColor(0x55cc99);
			a.setSelected(0, 0, true);
			a.setSelected(4, 4, false);
			selected("edited", a);
			var c:TextSnapshot = textSnapshot;
			selected("fresh", c);
			selected("after fresh", a);
			a.setSelected(8, 99, true);
			a.setSelected(0, 1, true);
			a.setSelected(3, 4, true);
			selected("final", a);
			b.setSelectColor(0x8855cc99);
			for each (p in [[0, 3], [1, 3], [1, 4], [9, 9], [-2, 0], [4, 8], [4, 9]])
				trace("final range", p, a.getSelected(p[0], p[1]));
			addEventListener(Event.ENTER_FRAME, restore);
			function restore(e:Event):void
			{
				removeEventListener(Event.ENTER_FRAME, restore);
				a.setSelectColor();
				addEventListener(Event.ENTER_FRAME, move);
			}
			function move(e:Event):void
			{
				removeEventListener(Event.ENTER_FRAME, move);
				var child:DisplayObject = getChildAt(0);
				var group:Sprite = new Sprite();
				addChild(group);
				group.addChild(child);
				selected("child moved", a);
				var local:TextSnapshot = group.textSnapshot;
				local.setSelected(1, 1, true);
				a.setSelected(0, 0, true);
				selected("new parent", local);
				removeChild(group);
				local.setSelected(1, 1, false);
				selected("parent removed", local);
				addChild(group);
				selected("parent returned", local);
				removeChild(group);
				var offstage:TextSnapshot = group.textSnapshot;
				addChild(group);
				selected("fresh offstage", local);
				local.setSelected(2, 2, true);
				addChild(child);
				selected("child returned", a);
				selected("old parent", local);
				group.addChild(child);
				var outer:Sprite = new Sprite();
				addChild(outer);
				outer.addChild(group);
				var inside:TextSnapshot = group.textSnapshot;
				inside.setSelected(0, 0, true);
				inside.setSelectColor(0x55cc99);
				var draw:BitmapData = new BitmapData(200, 120, true, 0);
				function pixel(label:String):void
				{
					draw.fillRect(draw.rect, 0);
					draw.draw(outer);
					trace(label, draw.getPixel32(40, 30).toString(16), draw.getPixel32(40, 42).toString(16));
				}
				pixel("normal cells");
				child.transform.colorTransform = new ColorTransform(1, 0, 1, 0.5);
				pixel("tinted child");
				group.transform.colorTransform = new ColorTransform(0, 1, 1, 0.5);
				pixel("tinted parent");
				group.alpha = 0;
				pixel("zero alpha");
				group.transform.colorTransform = new ColorTransform(1, 1, 1, 0, 0, 0, 0, -1);
				pixel("negative alpha offset");
				group.transform.colorTransform = new ColorTransform();
				child.transform.colorTransform = new ColorTransform();
				var fill:Shape = new Shape();
				fill.graphics.beginFill(0xff0000);
				fill.graphics.drawRect(0, 0, 200, 120);
				group.addChild(fill);
				fill.mask = child;
				pixel("selected mask");
				inside.setSelected(0, 0, false);
				pixel("cleared mask");
			}
		}
	}
}
