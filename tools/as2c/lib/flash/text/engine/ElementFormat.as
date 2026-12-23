// flash.text.engine.ElementFormat: how a part of a text looks. ADAPTATION: textRotation, kerning, ligatureLevel, digitCase and digitWidth
// are kept and change no picture: the letters come ready made, one after the other, upright (flash/text.c).
package flash.text.engine
{
	import flash.errors.IllegalOperationError;
	import flash.geom.Rectangle;
	import flash.text.TextRender;

	public final class ElementFormat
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
				throw new IllegalOperationError("Error #2184: The ElementFormat object is locked and cannot be modified.", 2184);
		}

		private var _fontDescription:FontDescription = null;
		public function get fontDescription():FontDescription { return _fontDescription; }
		public function set fontDescription(value:FontDescription):void
		{
			own();
			_fontDescription = value;
		}

		private var _fontSize:Number = 12;
		public function get fontSize():Number { return _fontSize; }
		public function set fontSize(value:Number):void
		{
			own();
			_fontSize = value;
		}

		private var _color:uint = 0;
		public function get color():uint { return _color; }
		public function set color(value:uint):void
		{
			own();
			_color = value;
		}

		private var _alpha:Number = 1;
		public function get alpha():Number { return _alpha; }
		public function set alpha(value:Number):void
		{
			own();
			_alpha = value;
		}

		private var _textRotation:String = TextRotation.AUTO;
		public function get textRotation():String { return _textRotation; }
		public function set textRotation(value:String):void
		{
			own();
			_textRotation = value;
		}

		private var _dominantBaseline:String = TextBaseline.ROMAN;
		public function get dominantBaseline():String { return _dominantBaseline; }
		public function set dominantBaseline(value:String):void
		{
			own();
			_dominantBaseline = value;
		}

		private var _alignmentBaseline:String = TextBaseline.USE_DOMINANT_BASELINE;
		public function get alignmentBaseline():String { return _alignmentBaseline; }
		public function set alignmentBaseline(value:String):void
		{
			own();
			_alignmentBaseline = value;
		}

		private var _baselineShift:Number = 0;
		public function get baselineShift():Number { return _baselineShift; }
		public function set baselineShift(value:Number):void
		{
			own();
			_baselineShift = value;
		}

		private var _kerning:String = Kerning.ON;
		public function get kerning():String { return _kerning; }
		public function set kerning(value:String):void
		{
			own();
			_kerning = value;
		}

		private var _trackingRight:Number = 0;
		public function get trackingRight():Number { return _trackingRight; }
		public function set trackingRight(value:Number):void
		{
			own();
			_trackingRight = value;
		}

		private var _trackingLeft:Number = 0;
		public function get trackingLeft():Number { return _trackingLeft; }
		public function set trackingLeft(value:Number):void
		{
			own();
			_trackingLeft = value;
		}

		private var _locale:String = "en";
		public function get locale():String { return _locale; }
		public function set locale(value:String):void
		{
			own();
			_locale = value;
		}

		private var _breakOpportunity:String = BreakOpportunity.AUTO;
		public function get breakOpportunity():String { return _breakOpportunity; }
		public function set breakOpportunity(value:String):void
		{
			own();
			_breakOpportunity = value;
		}

		private var _digitCase:String = DigitCase.DEFAULT;
		public function get digitCase():String { return _digitCase; }
		public function set digitCase(value:String):void
		{
			own();
			_digitCase = value;
		}

		private var _digitWidth:String = DigitWidth.DEFAULT;
		public function get digitWidth():String { return _digitWidth; }
		public function set digitWidth(value:String):void
		{
			own();
			_digitWidth = value;
		}

		private var _ligatureLevel:String = LigatureLevel.COMMON;
		public function get ligatureLevel():String { return _ligatureLevel; }
		public function set ligatureLevel(value:String):void
		{
			own();
			_ligatureLevel = value;
		}

		private var _typographicCase:String = TypographicCase.DEFAULT;
		public function get typographicCase():String { return _typographicCase; }
		public function set typographicCase(value:String):void
		{
			own();
			_typographicCase = value;
		}

		public function ElementFormat(fontDescription:FontDescription = null, fontSize:Number = 12, color:uint = 0x000000,
			alpha:Number = 1, textRotation:String = "auto", dominantBaseline:String = "roman",
			alignmentBaseline:String = "useDominantBaseline", baselineShift:Number = 0.0, kerning:String = "on",
			trackingRight:Number = 0.0, trackingLeft:Number = 0.0, locale:String = "en",
			breakOpportunity:String = "auto", digitCase:String = "default", digitWidth:String = "default",
			ligatureLevel:String = "common", typographicCase:String = "default")
		{
			this.fontDescription = fontDescription != null ? fontDescription : new FontDescription();
			this.fontSize = fontSize;
			this.color = color;
			this.alpha = alpha;
			this.textRotation = textRotation;
			this.dominantBaseline = dominantBaseline;
			this.alignmentBaseline = alignmentBaseline;
			this.baselineShift = baselineShift;
			this.kerning = kerning;
			this.trackingRight = trackingRight;
			this.trackingLeft = trackingLeft;
			this.locale = locale;
			this.breakOpportunity = breakOpportunity;
			this.digitCase = digitCase;
			this.digitWidth = digitWidth;
			this.ligatureLevel = ligatureLevel;
			this.typographicCase = typographicCase;
		}

		public function clone():ElementFormat
		{
			return new ElementFormat(fontDescription.clone(), fontSize, color, alpha, textRotation, dominantBaseline, alignmentBaseline, baselineShift, kerning,
				trackingRight, trackingLeft, locale, breakOpportunity, digitCase, digitWidth, ligatureLevel, typographicCase);
		}

		// ADAPTATION: the ready made fonts have an ascent and a descent only: the other places are the usual parts of the size
		public function getFontMetrics():FontMetrics
		{
			var up:Number = TextRender.ascent(fontDescription.fontName, fontSize), down:Number = TextRender.descent(fontDescription.fontName, fontSize);
			var line:Number = Math.max(1, fontSize / 20);
			return new FontMetrics(new Rectangle(0, -up * fontSize / Math.max(1, up + down), fontSize, fontSize), -up / 3, line, down / 3, line,
				fontSize / 5, 0.6, -fontSize / 3, 0.6);
		}

		// the text as it is drawn
		public function cased(text:String):String
		{
			return typographicCase == TypographicCase.UPPERCASE || typographicCase == TypographicCase.CAPS ? text.toUpperCase() :
				typographicCase == TypographicCase.LOWERCASE ? text.toLowerCase() : text;
		}
	}
}
