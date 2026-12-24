package flash.text {
	/**
	 * A text TextField.htmlText has read, and what was made from it: a game that builds a text with htmlText += in every
	 * frame sets the same ten or twenty texts again and again (Hack Slash Crawl's messages: a quarter of its game code,
	 * 2026-12-24). The last ones read are kept: such a text is neither read, nor told as HTML, nor laid out a second time.
	 * It belongs to one default format (TextField makes a new one when it changes, so to one field).
	 */
	public class HtmlRead {
		public static const KEPT:int = 48;
		public static const LONGEST:int = 4096; // (a longer text is read each time: the list stays small)

		public static var made:int = 0;         // how many were read (tests)
		private static var kept:Array = [];
		private static var next:int = 0;

		public var value:String;
		public var base:TextFormat;  // the default format it was read with
		public var out:String;       // the text without its tags
		public var parts:Array;      // where the format changes: [begin, the tags' format, ...], never changed
		public var tags:TextFormat;  // the whole text's when it has one format
		public var told:String;      // what htmlText gives back, in a field with several lines and in one with one
		public var toldLine:String;
		public var lines:Array;      // TextField.layout's, for this width
		public var width:Number = 0;
		public var wrapped:Boolean = false;

		public function HtmlRead() {
			made++;
		}

		public static function find(value:String, base:TextFormat):HtmlRead {
			for (var i:int = 0; i < kept.length; i++) {
				var r:HtmlRead = HtmlRead(kept[i]);
				if (r.base === base && r.value == value)
					return r;
			}
			return null;
		}

		public function keep():void {
			if (value.length > LONGEST)
				return;
			if (kept.length < KEPT) {
				kept.push(this);
				return;
			}
			kept[next] = this;
			next = (next + 1) % KEPT;
		}
	}
}
