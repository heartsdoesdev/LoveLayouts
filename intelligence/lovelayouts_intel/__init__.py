"""LoveLayouts Intelligence: a local, persistent library of gameplay knowledge.

Nothing in here places objects. The generator only ever sees what `export` writes out.
"""
from .db import Knowledge, Record
__all__ = ["Knowledge", "Record"]
