// flash.xml.XMLNode: the old (AS2) XML document model, a tree of nodes that a program walks and changes (XMLDocument reads one from
// a text). Programs read XML with E4X (the XML class) as a rule.
package flash.xml
{
	public class XMLNode
	{
		public var nodeType:uint;
		public var nodeName:String;
		public var nodeValue:String;
		public var attributes:Object = {};
		public var parentNode:XMLNode;
		public var childNodes:Array = [];
		public var nextSibling:XMLNode;
		public var previousSibling:XMLNode;

		public function XMLNode(type:uint, value:String)
		{
			nodeType = type;
			if (type == 1)
				nodeName = value;
			else
				nodeValue = value;
		}

		public function get firstChild():XMLNode { return childNodes.length > 0 ? childNodes[0] : null; }
		public function get lastChild():XMLNode { return childNodes.length > 0 ? childNodes[childNodes.length - 1] : null; }

		// ADAPTATION: in Flash these are plain variables, and a program that sets one makes the node's children by it: the children are a
		// list here, so the node takes the place of the first (last) one, or of all of them when it is null (T_XmlNodeFirst)
		public function set firstChild(node:XMLNode):void { setEnd(node, 0); }
		public function set lastChild(node:XMLNode):void { setEnd(node, childNodes.length - 1); }

		private function setEnd(node:XMLNode, at:int):void
		{
			if (node == null) {
				while (childNodes.length > 0)
					(childNodes[0] as XMLNode).removeNode();
				return;
			}
			var old:XMLNode = childNodes.length > 0 ? childNodes[at] : null;
			if (old == node)
				return;
			insertBefore(node, old);
			if (old != null)
				old.removeNode();
		}

		// a node that is in a tree leaves its place there
		public function appendChild(node:XMLNode):void
		{
			insertBefore(node, null);
		}

		// before: a child of this node (another one: nothing happens), null: at the end
		public function insertBefore(node:XMLNode, before:XMLNode):void
		{
			if (before != null && before.parentNode != this || node == before)
				return;
			for (var up:XMLNode = this; up != null; up = up.parentNode)
				if (up == node)
					return; // a node does not go into itself
			node.removeNode();
			var last:XMLNode = before != null ? before.previousSibling : lastChild;
			childNodes.splice(before != null ? childNodes.indexOf(before) : childNodes.length, 0, node);
			node.parentNode = this;
			node.previousSibling = last;
			node.nextSibling = before;
			if (last != null)
				last.nextSibling = node;
			if (before != null)
				before.previousSibling = node;
		}

		// it and what is in it leave the tree
		public function removeNode():void
		{
			if (parentNode == null)
				return;
			var at:int = parentNode.childNodes.indexOf(this);
			if (at >= 0)
				parentNode.childNodes.splice(at, 1);
			if (previousSibling != null)
				previousSibling.nextSibling = nextSibling;
			if (nextSibling != null)
				nextSibling.previousSibling = previousSibling;
			parentNode = previousSibling = nextSibling = null;
		}

		public function cloneNode(deep:Boolean):XMLNode
		{
			var copy:XMLNode = new XMLNode(nodeType, nodeType == XMLNodeType.ELEMENT_NODE ? nodeName : nodeValue);
			for (var k:String in attributes)
				copy.attributes[k] = attributes[k];
			for (var i:int = 0; deep && i < childNodes.length; i++)
				copy.appendChild((childNodes[i] as XMLNode).cloneNode(true));
			return copy;
		}

		// "a:b" is b with the prefix a; a text has neither
		public function get prefix():String
		{
			if (nodeName == null)
				return null;
			return nodeName.substring(0, Math.max(0, nodeName.indexOf(":")));
		}

		public function get localName():String
		{
			return nodeName == null ? null : nodeName.substring(nodeName.indexOf(":") + 1);
		}

		public function get namespaceURI():String { return nodeName == null ? null : getNamespaceForPrefix(prefix); }

		// what the nearest xmlns attribute, here or further up, says; null: none does
		public function getNamespaceForPrefix(prefix:String):String
		{
			var name:String = prefix == null || prefix == "" ? "xmlns" : "xmlns:" + prefix;
			for (var node:XMLNode = this; node != null; node = node.parentNode)
				if (node.attributes[name] != null)
					return node.attributes[name];
			return null;
		}

		public function getPrefixForNamespace(ns:String):String
		{
			for (var node:XMLNode = this; node != null; node = node.parentNode)
				for (var k:String in node.attributes)
					if (node.attributes[k] == ns && (k == "xmlns" || k.indexOf("xmlns:") == 0))
						return k.substring(6);
			return null;
		}

		public function hasChildNodes():Boolean { return childNodes.length > 0; }
		// the node as XML text, its attributes and children too (only "<name/>" before: audit, T_AuditLib)
		public function toString():String
		{
			if (nodeType != 1)
				return escapeText(nodeValue == null ? "" : nodeValue);
			var out:String = "<" + nodeName;
			for (var k:String in attributes)
				out += " " + k + "=\"" + escapeText(String(attributes[k])).split("\"").join("&quot;") + "\"";
			if (childNodes.length == 0)
				return out + " />";
			out += ">";
			for (var i:int = 0; i < childNodes.length; i++)
				out += (childNodes[i] as XMLNode).toString();
			return out + "</" + nodeName + ">";
		}

		private static function escapeText(s:String):String
		{
			return s.split("&").join("&amp;").split("<").join("&lt;").split(">").join("&gt;");
		}
	}
}
