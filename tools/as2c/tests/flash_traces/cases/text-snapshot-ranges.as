package
{
	import flash.display.*;
	import flash.events.Event;
	import flash.text.TextSnapshot;
	public class SnapshotRanges extends Sprite
	{
		public function SnapshotRanges()
		{
			addEventListener(Event.ENTER_FRAME, read);
		}
		private function read(e:Event):void
		{
			removeEventListener(Event.ENTER_FRAME, read);
			var s:TextSnapshot = textSnapshot;
			for each (var p:Array in [[-2, -1], [0, 1], [0, 2], [0, 8], [1, 1], [2, 4], [3, 2], [8, 99], [99, 99]])
			{
				trace(p, JSON.stringify(s.getText(p[0], p[1])), JSON.stringify(s.getText(p[0], p[1], true)));
			}
			s.setSelected(4, 5, true);
			trace("minimum end query", s.getSelected(1, int.MIN_VALUE), s.getSelected(1, int.MIN_VALUE + 1));
			s.setSelected(0, s.charCount, false);
			s.setSelected(1, int.MIN_VALUE, true);
			trace("minimum end selection", s.getSelectedText(), s.getText(1, int.MIN_VALUE));
			s.setSelected(1, int.MIN_VALUE + 1, false);
			trace("adjacent end clear", s.getSelectedText());
			var detached:Sprite = new Sprite();
			detached.addChild(getChildAt(0));
			var before:TextSnapshot = detached.textSnapshot;
			trace("detached", before.charCount, JSON.stringify(before.getText(0, 10)), JSON.stringify(s.getText(0, 10)));
			addChild(detached);
			trace("added", JSON.stringify(before.getText(0, 10)), JSON.stringify(detached.textSnapshot.getText(0, 10)));
			var attached:TextSnapshot = detached.textSnapshot;
			removeChild(detached);
			trace("removed container", attached.charCount, attached.findText(0, "W", true), JSON.stringify(attached.getText(0, 10)));
			addChild(detached);
			trace("returned container", JSON.stringify(attached.getText(0, 10)));
			var oldName:String = detached.name;
			detached.name = "renamed";
			trace("renamed", JSON.stringify(attached.getText(0, 10)));
			var replacement:Sprite = new Sprite();
			replacement.name = oldName;
			addChild(replacement);
			trace("replaced", JSON.stringify(attached.getText(0, 10)));
			removeChild(replacement);
			detached.name = oldName;
			trace("restored", JSON.stringify(attached.getText(0, 10)));
			trace("empty", JSON.stringify(new Sprite().textSnapshot.getText(0, 0)));
		}
	}
}
