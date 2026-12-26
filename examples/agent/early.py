#!/usr/bin/python3
"""Deliberately faulty test fixture for the early case."""
from consumer import serve

serve(fault="early")
