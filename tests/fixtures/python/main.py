"""
import not_an_import
"""
from __future__ import annotations
import os, numpy as np
import xml.etree.ElementTree
from django.db import models, connection as conn
from . import sibling
from ..pkg.mod import (
    one,
    two,  # why
)
from helpers import *
# import not_an_import

def f():
    import requests
    import importlib
    importlib.import_module("plugins.csv")
    importlib.import_module(name)
    __import__("plugins.xml")
    return f"import not_an_import"
