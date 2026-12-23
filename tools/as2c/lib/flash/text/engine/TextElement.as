package flash.text.engine
{
	import flash.events.EventDispatcher;

	public final class TextElement extends ContentElement
	{
		private var _text:String;

		public function TextElement(text:String = null, elementFormat:ElementFormat = null, eventMirror:EventDispatcher = null, textRotation:String = "rotate0")
		{
			super(elementFormat, eventMirror, textRotation);
			_text = text;
		}

		override public function get rawText():String { return _text; }
		override public function get text():String { return _text; }
		public function set text(value:String):void
		{
			_text = value;
			changed(0);
		}

		public function replaceText(beginIndex:int, endIndex:int, newText:String):void
		{
			var old:String = _text == null ? "" : _text;
			if (beginIndex < 0 || endIndex < beginIndex || endIndex > old.length)
				throw new RangeError("Error #2006: The supplied index is out of bounds.", 2006);
			_text = old.substring(0, beginIndex) + (newText == null ? "" : newText) + old.substring(endIndex);
			changed(beginIndex);
		}
	}
}
