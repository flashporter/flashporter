package
{
	import flash.display.*;
	import flash.events.Event;
	import flash.text.TextSnapshot;
	public dynamic class SnapshotTwins extends Sprite
	{
		public function SnapshotTwins()
		{
			addEventListener(Event.ENTER_FRAME, read);
		}
		private function read(e:Event):void
		{
			removeEventListener(Event.ENTER_FRAME, read);
			var a:DisplayObject = getChildAt(0), b:DisplayObject = getChildAt(1);
			var g:Sprite = new Sprite();
			addChild(g);
			g.addChild(a);
			var first:TextSnapshot = g.textSnapshot;
			function show(label:String, s:TextSnapshot):void
			{
				trace(label, s.charCount, s.getText(0, 99), s.getTextRunInfo(0, 99).length, s.hitTestTextNearPos(55, 40), s.hitTestTextNearPos(55, 100));
			}
			show("original", first);
			g.addChildAt(b, 0);
			show("shadowed", first);
			g.removeChild(a);
			show("replaced", first);
			var second:TextSnapshot = g.textSnapshot;
			g.addChildAt(a, 0);
			show("returned", first);
			show("longer replacement", second);
			g.setChildIndex(b, 0);
			first.setSelected(2, 2, true);
			trace("virtual glyph", first.getSelected(2, 2), first.getSelectedText(), JSON.stringify(first.getSelectedText(true)), second.getSelectedText(), JSON.stringify(second.getSelectedText(true)), first.getTextRunInfo(2, 2).length);
			first.setSelected(0, 0, true);
			trace("shared replacement", first.getSelectedText(), JSON.stringify(first.getSelectedText(true)), second.getSelectedText(), JSON.stringify(second.getSelectedText(true)));
			second.setSelected(0, 2, true);
			trace("short writer", first.getSelectedText(), second.getSelectedText());
			first.setSelected(3, 3, true);
			trace("long writer", first.getSelectedText(), second.getSelectedText());
			second.setSelected(0, 0, false);
			trace("short clear", first.getSelectedText(), second.getSelectedText());
			g.setChildIndex(a, 0);
			trace("returns to original", first.getSelectedText(), JSON.stringify(first.getSelectedText(true)), second.getSelectedText(), JSON.stringify(second.getSelectedText(true)));
		}
	}
}
