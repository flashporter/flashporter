// flash.text.engine.FontDescription: which font. ADAPTATION: renderingMode and cffHinting are kept and change no picture: the letters
// come ready made (flash/text.c).
package flash.text.engine
{
	import flash.errors.IllegalOperationError;

	public final class FontDescription
	{
		private var _locked:Boolean = false;

		// once it is locked it stays as it is: a clone() can be changed
		public function get locked():Boolean { return _locked; }
		public function set locked(value:Boolean):void
		{
			if (!value)
				own();
			_locked = value;
		}

		private function own():void
		{
			if (_locked)
				throw new IllegalOperationError("Error #2185: The FontDescription object is locked and cannot be modified.", 2185);
		}

		private var _fontName:String = "_serif";
		public function get fontName():String { return _fontName; }
		public function set fontName(value:String):void
		{
			own();
			_fontName = value;
		}

		private var _fontWeight:String = FontWeight.NORMAL;
		public function get fontWeight():String { return _fontWeight; }
		public function set fontWeight(value:String):void
		{
			own();
			_fontWeight = value;
		}

		private var _fontPosture:String = FontPosture.NORMAL;
		public function get fontPosture():String { return _fontPosture; }
		public function set fontPosture(value:String):void
		{
			own();
			_fontPosture = value;
		}

		private var _fontLookup:String = FontLookup.DEVICE;
		public function get fontLookup():String { return _fontLookup; }
		public function set fontLookup(value:String):void
		{
			own();
			_fontLookup = value;
		}

		private var _renderingMode:String = RenderingMode.CFF;
		public function get renderingMode():String { return _renderingMode; }
		public function set renderingMode(value:String):void
		{
			own();
			_renderingMode = value;
		}

		private var _cffHinting:String = CFFHinting.HORIZONTAL_STEM;
		public function get cffHinting():String { return _cffHinting; }
		public function set cffHinting(value:String):void
		{
			own();
			_cffHinting = value;
		}

		public function FontDescription(fontName:String = "_serif", fontWeight:String = "normal", fontPosture:String = "normal",
			fontLookup:String = "device", renderingMode:String = "cff", cffHinting:String = "horizontalStem")
		{
			this.fontName = fontName;
			this.fontWeight = fontWeight;
			this.fontPosture = fontPosture;
			this.fontLookup = fontLookup;
			this.renderingMode = renderingMode;
			this.cffHinting = cffHinting;
		}

		public function clone():FontDescription
		{
			return new FontDescription(fontName, fontWeight, fontPosture, fontLookup, renderingMode, cffHinting);
		}

		public static function isFontCompatible(fontName:String, fontWeight:String, fontPosture:String):Boolean { return false; }
		public static function isDeviceFontCompatible(fontName:String, fontWeight:String, fontPosture:String):Boolean { return true; }
	}
}
