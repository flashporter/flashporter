// What is known of the countries' ways to write numbers, dates and money (not a Flash class; flash.globalization's classes read it).
// ADAPTATION: Flash asks the operating system, the console has nothing to ask: these countries are known, another one's program gets
// the same language's (usingFallbackWarning) or en-US (usingDefaultWarning).
package flash.globalization
{
	public class LocaleData
	{
		// name, decimal separator, group separator, dates (long, medium, short), times (long, short), am, pm, first day of the week (0: Sunday),
		// currency, its sign, where it stands (CurrencyFormatter.positiveCurrencyFormat, negativeCurrencyFormat)
		private static const ALL:Array = [
			["en-US", ".", ",", "EEEE, MMMM d, yyyy", "MMM d, yyyy", "M/d/yyyy", "h:mm:ss a", "h:mm a", "AM", "PM", 0, "USD", "$", 0, 1],
			["en-GB", ".", ",", "d MMMM yyyy", "d MMM yyyy", "dd/MM/yyyy", "HH:mm:ss", "HH:mm", "AM", "PM", 1, "GBP", "£", 0, 1],
			["tr-TR", ",", ".", "d MMMM yyyy EEEE", "d MMM yyyy", "d.MM.yyyy", "HH:mm:ss", "HH:mm", "ÖÖ", "ÖS", 1, "TRY", "₺", 0, 1],
			["de-DE", ",", ".", "EEEE, d. MMMM yyyy", "d. MMM yyyy", "dd.MM.yyyy", "HH:mm:ss", "HH:mm", "AM", "PM", 1, "EUR", "€", 3, 8],
			["fr-FR", ",", "\u00A0", "EEEE d MMMM yyyy", "d MMM yyyy", "dd/MM/yyyy", "HH:mm:ss", "HH:mm", "AM", "PM", 1, "EUR", "€", 3, 8],
			["es-ES", ",", ".", "EEEE, d 'de' MMMM 'de' yyyy", "d MMM yyyy", "dd/MM/yyyy", "H:mm:ss", "H:mm", "a. m.", "p. m.", 1, "EUR", "€", 3, 8],
			["it-IT", ",", ".", "EEEE d MMMM yyyy", "d MMM yyyy", "dd/MM/yyyy", "HH:mm:ss", "HH:mm", "AM", "PM", 1, "EUR", "€", 3, 8],
			["nl-NL", ",", ".", "EEEE d MMMM yyyy", "d MMM yyyy", "d-M-yyyy", "HH:mm:ss", "HH:mm", "a.m.", "p.m.", 1, "EUR", "€", 2, 12],
			["pt-BR", ",", ".", "EEEE, d 'de' MMMM 'de' yyyy", "d MMM yyyy", "dd/MM/yyyy", "HH:mm:ss", "HH:mm", "AM", "PM", 0, "BRL", "R$", 2, 9],
			["ru-RU", ",", "\u00A0", "d MMMM yyyy", "d MMM yyyy", "dd.MM.yyyy", "H:mm:ss", "H:mm", "AM", "PM", 1, "RUB", "₽", 3, 8],
			["ja-JP", ".", ",", "yyyy年M月d日", "yyyy/MM/dd", "yyyy/MM/dd", "H:mm:ss", "H:mm", "午前", "午後", 0, "JPY", "￥", 0, 1]
		];
		// by language: the months, their short names, the days from Sunday, their short names; Russian's months in a date
		private static const NAMES:Object = {
			en: ["January February March April May June July August September October November December",
				"Jan Feb Mar Apr May Jun Jul Aug Sep Oct Nov Dec",
				"Sunday Monday Tuesday Wednesday Thursday Friday Saturday",
				"Sun Mon Tue Wed Thu Fri Sat"],
			tr: ["Ocak Şubat Mart Nisan Mayıs Haziran Temmuz Ağustos Eylül Ekim Kasım Aralık",
				"Oca Şub Mar Nis May Haz Tem Ağu Eyl Eki Kas Ara",
				"Pazar Pazartesi Salı Çarşamba Perşembe Cuma Cumartesi",
				"Paz Pzt Sal Çar Per Cum Cmt"],
			de: ["Januar Februar März April Mai Juni Juli August September Oktober November Dezember",
				"Jan Feb Mrz Apr Mai Jun Jul Aug Sep Okt Nov Dez",
				"Sonntag Montag Dienstag Mittwoch Donnerstag Freitag Samstag",
				"So Mo Di Mi Do Fr Sa"],
			fr: ["janvier février mars avril mai juin juillet août septembre octobre novembre décembre",
				"janv. févr. mars avr. mai juin juil. août sept. oct. nov. déc.",
				"dimanche lundi mardi mercredi jeudi vendredi samedi",
				"dim. lun. mar. mer. jeu. ven. sam."],
			es: ["enero febrero marzo abril mayo junio julio agosto septiembre octubre noviembre diciembre",
				"ene feb mar abr may jun jul ago sep oct nov dic",
				"domingo lunes martes miércoles jueves viernes sábado",
				"dom lun mar mié jue vie sáb"],
			it: ["gennaio febbraio marzo aprile maggio giugno luglio agosto settembre ottobre novembre dicembre",
				"gen feb mar apr mag giu lug ago set ott nov dic",
				"domenica lunedì martedì mercoledì giovedì venerdì sabato",
				"dom lun mar mer gio ven sab"],
			nl: ["januari februari maart april mei juni juli augustus september oktober november december",
				"jan feb mrt apr mei jun jul aug sep okt nov dec",
				"zondag maandag dinsdag woensdag donderdag vrijdag zaterdag",
				"zo ma di wo do vr za"],
			pt: ["janeiro fevereiro março abril maio junho julho agosto setembro outubro novembro dezembro",
				"jan fev mar abr mai jun jul ago set out nov dez",
				"domingo segunda-feira terça-feira quarta-feira quinta-feira sexta-feira sábado",
				"dom seg ter qua qui sex sáb"],
			ru: ["январь февраль март апрель май июнь июль август сентябрь октябрь ноябрь декабрь",
				"янв фев мар апр май июн июл авг сен окт ноя дек",
				"воскресенье понедельник вторник среда четверг пятница суббота",
				"вс пн вт ср чт пт сб",
				"января февраля марта апреля мая июня июля августа сентября октября ноября декабря"],
			ja: ["1月 2月 3月 4月 5月 6月 7月 8月 9月 10月 11月 12月",
				"1月 2月 3月 4月 5月 6月 7月 8月 9月 10月 11月 12月",
				"日曜日 月曜日 火曜日 水曜日 木曜日 金曜日 土曜日",
				"日 月 火 水 木 金 土"]
		};

		public static function names():Vector.<String>
		{
			var out:Vector.<String> = new Vector.<String>();
			for each (var one:Array in ALL)
				out.push(one[0]);
			return out;
		}

		// "tr_TR", "tr-tr@x=y" -> the country's entry, or the language's first, or the first of all
		public static function find(name:String):Array
		{
			var plain:String = (name == null ? "" : name).split("@")[0].split("_").join("-").toLowerCase(), first:Array = null;
			for each (var one:Array in ALL) {
				if (one[0].toLowerCase() == plain)
					return one;
				if (first == null && one[0].substr(0, 2) == plain.split("-")[0])
					first = one;
			}
			return first != null ? first : ALL[0];
		}

		// how far that entry is what was asked for (lastOperationStatus)
		public static function status(name:String, found:Array):String
		{
			if (name == null || name == LocaleID.DEFAULT)
				return LastOperationStatus.NO_ERROR;
			var plain:String = name.split("@")[0].split("_").join("-").toLowerCase();
			return plain == found[0].toLowerCase() ? LastOperationStatus.NO_ERROR : plain.split("-")[0] == found[0].substr(0, 2) ?
				LastOperationStatus.USING_FALLBACK_WARNING : LastOperationStatus.USING_DEFAULT_WARNING;
		}

		// which: 0 the months, 1 their short names, 2 the days, 3 their short names, 4 the months in a date
		public static function words(found:Array, which:int):Array
		{
			var all:Array = NAMES[found[0].substr(0, 2)];
			return String(which < all.length ? all[which] : all[0]).split(" ");
		}

		// a number with its separators. fraction: digits after the point; places: "3;*" all groups of three, "3;2;*" the first of three
		public static function digits(value:Number, fraction:int, decimal:String, group:String, places:String, leadingZero:Boolean, trailingZeros:Boolean,
			first:uint):String
		{
			var text:String = Math.abs(value).toFixed(Math.max(0, Math.min(20, fraction)));
			var whole:String = text.split(".")[0], rest:String = text.indexOf(".") < 0 ? "" : text.split(".")[1];
			while (!trailingZeros && rest.length > 0 && rest.charAt(rest.length - 1) == "0")
				rest = rest.substr(0, rest.length - 1);
			if (whole == "0" && !leadingZero && rest.length > 0)
				whole = "";
			if (group != "" && places != "") {
				var sizes:Array = places.split(";"), at:int = 0, out:String = "", size:int = 3;
				while (whole.length > 0) {
					if (at < sizes.length && sizes[at] != "*")
						size = Math.max(1, int(sizes[at]));
					else if (at >= sizes.length)
						size = whole.length; // ("3": one group, the rest as it is)
					at++;
					out = whole.substring(Math.max(0, whole.length - size)) + (out == "" ? "" : group + out);
					whole = whole.substring(0, Math.max(0, whole.length - size));
				}
				whole = out;
			}
			text = whole + (rest.length > 0 ? decimal + rest : "");
			if (first == NationalDigitsType.EUROPEAN)
				return text;
			var other:String = "";
			for (var i:int = 0; i < text.length; i++) {
				var c:int = text.charCodeAt(i);
				other += c >= 48 && c < 58 ? String.fromCharCode(first + c - 48) : text.charAt(i);
			}
			return other;
		}

		// the number that begins at `from`: [value, the place after it], null: there is none
		public static function read(text:String, from:int, decimal:String, group:String, first:uint):Array
		{
			var plain:String = "", i:int = from, point:Boolean = false, any:Boolean = false;
			for (; i < text.length; i++) {
				var c:int = text.charCodeAt(i), char:String = text.charAt(i);
				var digit:int = c >= 48 && c < 58 ? c - 48 : c >= first && c < first + 10 ? c - first : -1;
				if (digit >= 0) {
					plain += digit;
					any = true;
				} else if (char == decimal && !point) {
					plain += ".";
					point = true;
				} else if (!(char == group && any && !point || c == 0xA0 && group == "\u00A0"))
					break;
			}
			return any ? [Number(plain), i] : null;
		}
	}
}
