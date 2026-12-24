// 2026-12-24: an instance that is hidden in Flash's editor (the Visible box of its properties: PlaceObject3's visible field) was
// shown: tools/swftimeline did not carry the field over. The SWF is tests/timeline_case.py: depth 1 is hidden, shown by frame 2
// and hidden by frame 4; depth 2 is hidden and moved by frame 3. The expected lines are the SWF specification's; not run in
// Flash Player.
package {
	import flash.display.DisplayObject;
	import flash.display.MovieClip;
	import flash.display.SwfTimeline;

	public class T_SwfHidden {
		private static function look(m:MovieClip, frame:int):void {
			m.gotoAndStop(frame);
			var a:DisplayObject = m.getChildAt(0), b:DisplayObject = m.getChildAt(1);
			trace(m.currentFrame, m.numChildren, a.visible, b.visible, b.x);
		}

		public static function run():void {
			var m:MovieClip = SwfTimeline.create(20) as MovieClip;
			for each (var frame:int in [1, 2, 3, 4, 2, 1, 4, 3])
				look(m, frame);
			// a program that shows it keeps it so while the timeline says nothing new of it
			m.gotoAndStop(1);
			m.getChildAt(1).visible = true;
			look(m, 2);
			look(m, 3);
		}
	}
}
