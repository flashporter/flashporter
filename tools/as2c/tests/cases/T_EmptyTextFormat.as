package {
	import flash.text.TextField;
	import flash.text.TextFormat;

	/** 2026-12-24: getTextFormat of a field without text gave the default format. In Flash all of it is null: OpenFL's
	 * test_getTextFormat (tests/textfield/src/TextFieldTest.hx, MIT), which OpenFL's CI runs in Adobe AIR as well. */
	public class T_EmptyTextFormat {
		public static function run():void {
			var t:TextField = new TextField(), f:TextFormat = t.getTextFormat();
			trace(f != null, f.font, f.size, f.color, f.align);
			t.defaultTextFormat = new TextFormat("_sans", 20, 0xFF0000);
			trace(t.getTextFormat().size, t.defaultTextFormat.size);
			// what games do with it: change one thing and give it back; the rest stays
			f = t.getTextFormat();
			f.color = 0x00FF00;
			t.setTextFormat(f);
			t.defaultTextFormat = f;
			t.text = "a";
			trace(t.getTextFormat().size, uint(t.getTextFormat().color).toString(16));
			t.text = "";
			trace(t.getTextFormat().size);
		}
	}
}
