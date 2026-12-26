#!/usr/bin/python3
"""Deliberately faulty test fixture for the retry case."""
from consumer import serve

serve(fault="retry")
