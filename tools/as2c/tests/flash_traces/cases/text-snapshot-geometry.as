package
{
	import flash.display.*;
	import flash.events.Event;
	import flash.geom.*;
	import flash.text.TextSnapshot;
	public class SnapshotGeometry extends Sprite
	{
		public function SnapshotGeometry()
		{
			addEventListener(Event.ENTER_FRAME, read);
		}
		private function read(e:Event):void
		{
			removeEventListener(Event.ENTER_FRAME, read);
			var a:DisplayObject = getChildAt(0);
			var s:TextSnapshot = textSnapshot;
			var keys:Array = ["indexInRun", "font", "color", "height", "matrix_a", "matrix_b", "matrix_c", "matrix_d", "matrix_tx", "matrix_ty", "corner0x", "corner0y", "corner1x", "corner1y", "corner2x", "corner2y", "corner3x", "corner3y", "selected"];
			function rows(snap:TextSnapshot, i:int, j:int):void
			{
				var rr:Array = snap.getTextRunInfo(i, j);
				trace("range", i, j, rr.length);
				for each (var r:Object in rr)
				{
					var parts:Array = [];
					for each (var k:String in keys)
						parts.push(r[k]);
					trace("row", parts.join(" "));
				}
			}
			rows(s, 0, 9);
			rows(s, 1, 1);
			rows(s, 6, 2);
			rows(s, 20, 20);
			rows(s, -10, 0);
			for each (var p:Array in [[40, 40, 0], [39.95, 40, 0], [49.75, 40, 0], [49.8, 40, 0], [52, 40, 2], [52, 40, 2.25], [52, 40, 2.3], [52, 40, 3], [40, 24.4, 0], [40, 43.9, 0], [40, 44, 0], [43, 35, -1], [0, 0, 100]])
				trace("hit", p, s.hitTestTextNearPos(p[0], p[1], p[2]));
			for each (p in [[49.76, 35, 0], [49.774, 35, 0], [49.775, 35, 0], [49.78, 35, 0], [49.799, 35, 0], [40, 20, 20], [40, 44, 12], [52, 40, 9], [52, 40, 10], [100, 100, 30], [100, 100, 50], [52, 40, -10], [100, 100, Number.NEGATIVE_INFINITY], [100, 100, Number.POSITIVE_INFINITY], [Number.POSITIVE_INFINITY, 40, Number.POSITIVE_INFINITY], [40, Number.NEGATIVE_INFINITY, Number.POSITIVE_INFINITY], [NaN, 40, Number.POSITIVE_INFINITY]])
				trace("near", p, s.hitTestTextNearPos(p[0], p[1], p[2]));
			a.transform.matrix = new Matrix(0.75, 0.5, -0.25, 1.3, -1.15, -3.3);
			rows(s, 0, 1);
			a.transform.matrix = new Matrix(0, 2, -1, 0, 100, 50);
			this.x = 11;
			this.y = 7;
			this.scaleX = 1.5;
			rows(s, 0, 0);
			rows(textSnapshot, 0, 0);
			var n:TextSnapshot = textSnapshot;
			for each (p in [[100, 50, 0], [102, 55, 0], [100, 65, 0], [103, 68, 0], [100, 80, 0], [140, 50, 0], [162, 85, 0], [40, 40, 0]])
				trace("matrix-hit", p, n.hitTestTextNearPos(p[0], p[1], p[2]));
			var isolated:Sprite = new Sprite();
			addChild(isolated);
			isolated.addChild(a);
			trace("moved", n.getTextRunInfo(0, 3).length, n.getTextRunInfo(4, 8).length, n.hitTestTextNearPos(100, 50), n.hitTestTextNearPos(40, 100));
			var one:TextSnapshot = isolated.textSnapshot;
			a.transform.matrix = new Matrix(0.75, 0.5, -0.25, 1.3, -1.15, -3.3);
			for each (var cell:Object in one.getTextRunInfo(0, 1))
			{
				for (var corner:int = 0; corner < 4; corner++)
					trace("corner", corner, one.hitTestTextNearPos(cell["corner" + corner + "x"], cell["corner" + corner + "y"]));
			}
			a.transform.matrix = new Matrix();
			for each (var d:Number in [12.90, 12.95, 13])
				trace("threshold", d, one.hitTestTextNearPos(-8, -6, d));
			for each (d in [12.99, 13.00])
				trace("exact threshold", d, one.hitTestTextNearPos(-8.1, -5.85, d));
			for each (d in [2317, 2317.05, 3277, 32766.9999, 32767])
				trace("large radius", d, one.hitTestTextNearPos(-8.1, -5.85, d));
			for each (var gap:int in [32766, 32767])
				trace("distant glyph", gap, one.hitTestTextNearPos((98 - gap) / 20, -117 / 20, Number.POSITIVE_INFINITY));
			a.transform.matrix = new Matrix(0, 0, 0, 0, 30, 30);
			for each (p in [[30, 30], [100, 100], [1000, 0], [-0.05, 0], [1000, 1000]])
				trace("singular", p, one.hitTestTextNearPos(p[0], p[1]));
			var detached:Sprite = new Sprite();
			detached.addChild(a);
			rows(detached.textSnapshot, 0, 1);
			trace("detached child", one.getTextRunInfo(0, 3).length, one.hitTestTextNearPos(30, 30));
			isolated.addChild(a);
			removeChild(isolated);
			trace("detached parent", one.getTextRunInfo(0, 3).length, one.hitTestTextNearPos(30, 30));
			addChild(isolated);
			trace("reattached parent", one.getTextRunInfo(0, 3).length, one.hitTestTextNearPos(30, 30));
		}
	}
}
