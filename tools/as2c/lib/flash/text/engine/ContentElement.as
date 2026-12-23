// flash.text.engine.ContentElement: a part of a TextBlock's content: a TextElement, a GraphicElement, or a GroupElement of them.
package flash.text.engine
{
	import flash.events.EventDispatcher;

	public class ContentElement
	{
		public static const GRAPHIC_ELEMENT:uint = 0xFDEF; // the character that stands for a graphic in a text

		private var _format:ElementFormat;
		private var _mirror:EventDispatcher;
		public var _group:GroupElement; // (set by GroupElement and TextBlock)
		public var _block:TextBlock;
		public var textRotation:String;
		public var userData:*;

		public function ContentElement(elementFormat:ElementFormat = null, eventMirror:EventDispatcher = null, textRotation:String = "rotate0")
		{
			_format = elementFormat;
			_mirror = eventMirror;
			this.textRotation = textRotation;
		}

		public function get elementFormat():ElementFormat { return _format; }
		public function set elementFormat(value:ElementFormat):void
		{
			_format = value;
			changed(0);
		}

		public function get eventMirror():EventDispatcher { return _mirror; }
		public function set eventMirror(value:EventDispatcher):void
		{
			_mirror = value;
			changed(0);
		}

		public function get groupElement():GroupElement { return _group; }
		public function get textBlock():TextBlock { return _group != null ? _group.textBlock : _block; }
		public function get rawText():String { return null; }
		public function get text():String { return rawText; }

		// where it begins in its block's text, -1: it is in none
		public function get textBlockBeginIndex():int
		{
			if (textBlock == null)
				return -1;
			return _group != null ? _group.textBlockBeginIndex + _group.placeOf(this) : 0;
		}

		// from its character `at` on it is another text: the lines from there are no longer right
		public function changed(at:int):void
		{
			var block:TextBlock = textBlock;
			if (block != null)
				block.contentChanged(textBlockBeginIndex + at);
		}

		// the elements with characters of their own, in their order
		public function leaves(into:Array):void
		{
			into.push(this);
		}
	}
}
