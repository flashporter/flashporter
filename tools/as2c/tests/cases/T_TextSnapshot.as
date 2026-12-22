// flash.text.TextSnapshot and DisplayObjectContainer.textSnapshot (2026-12-23): neither was there. The answers are the
// ActionScript reference's: line ends are no characters of the snapshot, an end that is not after the beginning is one character,
// a selection adds to the one before.
package {
	import flash.display.Shape;
	import flash.display.Sprite;
	import flash.display.SwfCharacter;
	import flash.text.StaticText;
	import flash.text.TextField;
	import flash.text.TextSnapshot;

	public class T_TextSnapshot {
		private static function text(s:String, x:Number):StaticText {
			var c:SwfCharacter = new SwfCharacter();
			c.text = s;
			var t:StaticText = new StaticText(c);
			t.x = x;
			return t;
		}

		public static function run():void {
			var clip:Sprite = new Sprite();
			trace(clip.textSnapshot.charCount, clip.textSnapshot.getText(0, 5) == "");
			clip.addChild(text("Hello\nWorld", 10));
			clip.addChild(new Shape());
			var field:TextField = new TextField();
			field.text = "not static";
			clip.addChild(field);
			clip.addChild(text("hello again", 40));
			var s:TextSnapshot = clip.textSnapshot;
			trace(s.charCount);
			trace(s.getText(0, s.charCount));
			trace(s.getText(0, s.charCount, true).split("\n").join("|"));
			trace(s.getText(-3, 2), s.getText(4, 0), s.getText(19, 99));
			trace(s.findText(0, "hello", true), s.findText(0, "hello", false), s.findText(1, "HELLO", false), s.findText(0, "field", false));
			trace(s.getSelected(0, s.charCount), s.getSelectedText() == "");
			s.setSelected(0, 2, true);
			s.setSelected(10, 13, true);
			s.setSelected(1, 0, false);
			trace(s.getSelectedText(), s.getSelected(0, 1), s.getSelected(1, 5));
			var info:Array = s.getTextRunInfo(9, 11);
			trace(info.length, info[0].indexInRun, info[0].selected, info[0].matrix_tx, info[1].selected, info[1].matrix_tx);
			trace(s.hitTestTextNearPos(12, 5, 100));
			// it is of the moment it was asked for
			clip.removeChildAt(0);
			trace(s.charCount, clip.textSnapshot.charCount);
		}
	}
}
