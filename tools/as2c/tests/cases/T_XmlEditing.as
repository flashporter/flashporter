package {
	// E4X's editing methods (ECMA-357 13.4.4.18, .19, .26, .29, .32, .33): as2c knew none of them, a call did nothing or gave
	// null, x.b[0] = v was lost, XML.prettyPrinting was not read (2026-12-24).
	public class T_XmlEditing {
		private static function show(what:String, x:*):void {
			trace(what + ": " + (x == null ? String(x) : x.toXMLString()));
		}

		private static function abc():XML {
			return <r><a>1</a><b>2</b><c>3</c></r>;
		}

		private static function untyped(x:*):void {
			x.insertChildBefore(x.b, <n/>);
			x.prependChild(<first/>);
			x.replace("c", <z/>);
			show("untyped", x);
			trace(x.contains(x.copy()), x.insertChildAfter(<q/>, <n/>));
			x.b.setChildren("two");
			x.normalize();
			show("untyped", x);
		}

		public static function run():void {
			XML.prettyPrinting = false;
			trace(XML.prettyPrinting, XML.prettyIndent);
			var x:XML = abc();
			show("after a", x.insertChildAfter(x.a[0], <n/>));
			show("after a list of one", x.insertChildAfter(x.c, <m/>));
			show("after null: first", x.insertChildAfter(null, <f/>));
			show("before b", x.insertChildBefore(x.b[0], <k/>));
			show("before null: last", x.insertChildBefore(null, <l/>));
			trace("not a child: " + (x.insertChildAfter(<a>1</a>, <no/>) == null), x.no.length());
			trace("index", x.k[0].childIndex(), x.l[0].parent() === x);

			x = abc();
			show("a list", x.insertChildBefore(x.b[0], <p/> + <q/>));
			show("a text", x.insertChildBefore(x.b[0], "t & u"));
			show("prepend", x.prependChild("start"));
			trace(x.text().length(), x.text().toString());
			show("into text", (<s>hi</s>).prependChild(<b/>));
			show("into empty", (<s/>).prependChild(<b/>));

			x = abc();
			show("move c before a", x.insertChildBefore(x.a[0], x.c[0]));
			trace(x.children().length(), x.c[0].childIndex());

			x = abc();
			show("replace name", x.replace("b", <n>new</n>));
			show("replace index", x.replace(0, "text"));
			show("replace none", x.replace("none", <n/>));
			show("replace past the end", x.replace(9, <e/>));
			show("replace all", x.replace("*", <only/>));
			x = <r><a/><b/><a/><a/></r>;
			show("replace several", x.replace("a", <n/> + <m/>));
			var given:XML = <g/>;
			x.replace("b", given);
			given.@late = 1;
			show("a copy goes in", x);

			x = abc();
			show("setChildren", x.setChildren(<n/>));
			show("setChildren list", x.setChildren(abc().children()));
			show("setChildren own", x.setChildren(x.b));
			show("setChildren text", x.setChildren("just text"));
			show("setChildren empty", x.setChildren(""));

			x = <r/>;
			x.appendChild("one");
			x.appendChild(" two");
			x.appendChild(<b/>);
			x.appendChild("  ");
			trace(x.children().length());
			x.normalize();
			trace(x.children().length());
			show("normalize", x);

			trace("contains", x.contains(x), x.contains(x.copy()), x.contains(<r/>), abc().children().contains(<b>2</b>), abc().children().contains(<b>3</b>));

			x = abc();
			x.b[0] = "nine & ten";
			show("item text", x);
			x.b[0] = <d e="1"/>;
			show("item node", x);
			x.b[0] = "again";
			show("past the end, none", x);
			x.b[1] = "more";
			show("past the end", x);
			x = <r><i id="1">a</i><i id="2">b</i><z/></r>;
			x.i[1] = 7;
			x.i[2] = "c";
			show("attributes stay", x);
			var l:XMLList = x.i;
			l[0] = <j/>;
			show("through a list", x);
			trace(l.length(), l[0].name(), l.copy()[1].@id, l.hasComplexContent(), x.children().hasComplexContent());

			x = abc();
			x.a[0].setLocalName("renamed");
			show("setLocalName", x);
			try {
				x.b[0].appendChild("");
				x.b[0].insertChildAfter(null, x);
				trace("no error");
			} catch (e:TypeError) {
				trace(e.errorID);
			}
			untyped(abc());

			XML.prettyPrinting = true;
			show("pretty", <r><a><b/></a></r>);
			XML.prettyIndent = 4;
			show("indent 4", <r><a><b/></a></r>);
			XML.prettyIndent = 2;
		}
	}
}
