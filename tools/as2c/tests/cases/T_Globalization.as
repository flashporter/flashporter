// flash.globalization (2026-12-23): the package was missing.
package {
	import flash.globalization.*;

	public class T_Globalization {
		private static function numbers(name:String):void {
			var n:NumberFormatter = new NumberFormatter(name), c:CurrencyFormatter = new CurrencyFormatter(name);
			trace(name, n.actualLocaleIDName, n.lastOperationStatus, n.formatNumber(-1234567.891), n.formatInt(1000), c.format(1254.5, true), c.format(-3, false));
		}

		public static function run():void {
			for each (var name:String in ["en-US", "tr-TR", "de_DE", "fr-CA", "xx-YY", LocaleID.DEFAULT])
				numbers(name);
			var n:NumberFormatter = new NumberFormatter("en-US");
			n.fractionalDigits = 4;
			n.trailingZeros = false;
			n.leadingZero = false;
			trace(n.formatNumber(0.25), n.formatNumber(0), n.formatNumber(-0.00001), n.formatNumber(3));
			n.groupingPattern = "3;2;*";
			n.negativeNumberFormat = 0;
			trace(n.formatNumber(-123456789), n.parseNumber(" 1,234.5 "), n.parseNumber("12 apples"), n.lastOperationStatus);
			var r:NumberParseResult = n.parse("about -12.75 degrees");
			trace(r.value, r.startIndex, r.endIndex);
			n.useGrouping = false;
			n.digitsType = NationalDigitsType.ARABIC_INDIC;
			trace(n.formatInt(1234) == "\u0661\u0662\u0663\u0664", n.parseNumber("\u0661\u0662"));
			var c:CurrencyFormatter = new CurrencyFormatter("de-DE");
			var p:CurrencyParseResult = c.parse("-1.234,50 €");
			trace(p.value, p.currencyString, c.formattingWithCurrencySymbolIsSafe("EUR"), c.formattingWithCurrencySymbolIsSafe("USD"));
			c.setCurrency("CAD", "$");
			c.positiveCurrencyFormat = 2;
			trace(c.format(5, true), c.currencyISOCode);

			var t:Date = new Date(2010, 2, 5, 14, 7, 9, 45);
			for each (name in ["en-US", "tr-TR", "de-DE", "es-ES", "ru-RU"]) {
				var d:DateTimeFormatter = new DateTimeFormatter(name);
				trace(d.format(t));
				d.setDateTimeStyles(DateTimeStyle.SHORT, DateTimeStyle.SHORT);
				trace(d.format(t), d.getFirstWeekday(), d.getMonthNames()[7], d.getWeekdayNames(DateTimeNameStyle.LONG_ABBREVIATION)[1]);
			}
			d = new DateTimeFormatter("en-US", DateTimeStyle.NONE, DateTimeStyle.SHORT);
			trace(d.format(t), d.getDateTimePattern());
			d.setDateTimePattern("yy.M.dd 'o''clock' hh KK D QQQ SSS G");
			trace(d.format(t), d.getDateStyle());
			d.setDateTimePattern("yyyy-MM-dd HH:mm Z");
			trace(d.formatUTC(new Date(Date.UTC(2020, 11, 31, 23, 59))));

			var tools:StringTools = new StringTools("tr-TR");
			trace(tools.toUpperCase("ırmak iki"), tools.toLowerCase("IĞDIR İZMİR"), new StringTools("en-US").toUpperCase("iki"));

			var a:Collator = new Collator("en-US");
			trace(["Zebra", "éclair", "apple", "Eclair", "eclair", "apples", "_x", "10", "9"].sort(a.compare));
			trace(a.equals("Resume", "résumé"), new Collator("en-US", CollatorMode.MATCHING).equals("Resume", "résumé"));
			trace(["şal", "sal", "tel", "çam", "cam", "dal", "ılık", "ilik", "hal"].sort(new Collator("tr-TR").compare));
			a.numericComparison = true;
			trace(a.compare("file 9", "file 10"), a.compare("a", "a"));

			var l:LocaleID = new LocaleID("zh_hant-tw@calendar=roc;x=1");
			trace(l.name, l.getLanguage(), l.getScript(), l.getRegion(), l.getKeysAndValues().calendar, l.isRightToLeft(), new LocaleID("ar-EG").isRightToLeft());
			trace(LocaleID.determinePreferredLocales(Vector.<String>(["fr-CA", "en-GB"]), Vector.<String>(["en-US", "en-GB", "fr-FR", "de-DE"])));
			trace(NumberFormatter.getAvailableLocaleIDNames().length > 5);
		}
	}
}
