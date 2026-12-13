"""Export the local EPSG:3826 village polygons and their unique outline edges."""

import argparse
import bisect
from contextlib import closing
import json
from pathlib import Path
import sqlite3
import struct


PROJECT = Path(__file__).resolve().parents[1]
SOURCE = PROJECT.parent / "DataSet/02_行政區域與邊界/QGIS/民雄邊界.gpkg"
OUTPUT = PROJECT / "Content/Minxiong/VillageBoundaries.json"


def read_wkb_header(data, offset, expected_type):
    byte_order = data[offset]
    if byte_order not in (0, 1):
        raise ValueError("Invalid WKB byte order")
    endian = "<" if byte_order == 1 else ">"
    geometry_type, count = struct.unpack_from(endian + "II", data, offset + 1)
    if geometry_type != expected_type or not count:
        raise ValueError("Expected a nonempty, two-dimensional WKB geometry")
    return endian, count, offset + 9


def read_polygons(data):
    if len(data) < 8 or data[:3] != b"GP\x00" or data[3] & 0xF0:
        raise ValueError("Expected a standard, nonempty GeoPackage geometry")
    flags = data[3]
    endian = "<" if flags & 1 else ">"
    crs, = struct.unpack_from(endian + "i", data, 4)
    if crs != 3826:
        raise ValueError(f"Expected EPSG:3826, found {crs}")

    envelope = (flags >> 1) & 7
    if envelope not in (0, 1):
        raise ValueError("Expected no envelope or a two-dimensional envelope")
    _, polygon_count, offset = read_wkb_header(data, 8 + 32 * envelope, 6)
    polygons = []
    for _ in range(polygon_count):
        endian, ring_count, offset = read_wkb_header(data, offset, 3)
        polygon = []
        for _ in range(ring_count):
            count, = struct.unpack_from(endian + "I", data, offset)
            start = offset + 4
            offset = start + count * 16
            ring = [
                (round(east, 3), round(north, 3))
                for east, north in struct.iter_unpack(endian + "dd", data[start:offset])
            ]
            if count < 4 or len(ring) != count or ring[0] != ring[-1]:
                raise ValueError("Expected a closed polygon ring with at least four points")
            polygon.append(ring)
        polygons.append(polygon)
    if offset != len(data):
        raise ValueError("Unexpected geometry length")
    return polygons


def interior_label(polygons):
    # Scan each part near its middle, between adjacent vertex elevations so
    # the scanline cannot coincide with a horizontal edge or a vertex.
    best_width = 0.0
    label = None
    for polygon in polygons:
        heights = sorted({north for ring in polygon for _, north in ring})
        if len(heights) < 2:
            continue
        middle = bisect.bisect_right(heights, (heights[0] + heights[-1]) / 2)
        north = (heights[middle - 1] + heights[middle]) / 2
        crossings = sorted(
            east_a + (north - north_a) * (east_b - east_a) / (north_b - north_a)
            for ring in polygon
            for (east_a, north_a), (east_b, north_b) in zip(ring, ring[1:])
            if (north_a > north) != (north_b > north)
        )
        # Every other interval is inside; enclosed holes subtract intervals.
        for left, right in zip(crossings[::2], crossings[1::2]):
            if right - left > best_width:
                best_width = right - left
                label = ((left + right) / 2, north)
    if label is None:
        raise ValueError("No interior point for village label")
    return label


def export(source):
    villages = []
    edge_owners = {}
    uri = source.resolve().as_uri() + "?mode=ro&immutable=1"
    with closing(sqlite3.connect(uri, uri=True)) as database:
        records = database.execute(
            'SELECT VILLCODE, VILLNAME, geom FROM "民雄邊界" ORDER BY VILLCODE'
        ).fetchall()
    if len(records) != 28 or len({code for code, _, _ in records}) != 28:
        raise ValueError("Expected 28 villages with distinct identification codes")

    for owner, (code, name, geometry) in enumerate(records):
        if not code or not name or not name.strip():
            raise ValueError("Each village requires a code and a display name")
        polygons = read_polygons(geometry)
        villages.append(
            dict(code=code, name=name, polygons=polygons, label=interior_label(polygons))
        )
        for polygon in polygons:
            for ring in polygon:
                for first, last in zip(ring, ring[1:]):
                    if first != last:
                        edge = (first, last) if first < last else (last, first)
                        edge_owners.setdefault(edge, set()).add(owner)

    segments = []
    for (first, last), owners in edge_owners.items():
        if len(owners) > 2:
            raise ValueError("A boundary segment has more than two village owners")
        segments.append((*first, *last, *sorted(owners)))
    return dict(villages=villages, segments=segments)


def encode(data):
    sections = []
    for key, entries in data.items():
        lines = ",\n".join(
            "    " + json.dumps(entry, ensure_ascii=False, separators=(",", ":"))
            for entry in entries
        )
        sections.append(f'  "{key}": [\n{lines}\n  ]')
    return ("{\n" + ",\n".join(sections) + "\n}\n").encode("utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, default=SOURCE)
    parser.add_argument("--output", type=Path, default=OUTPUT)
    parser.add_argument("--check", action="store_true", help="compare without writing files")
    args = parser.parse_args()

    try:
        data = export(args.source)
        contents = encode(data)
        if args.check:
            if args.output.read_bytes() != contents:
                parser.error(f"{args.output} differs from the GeoPackage export")
        else:
            args.output.parent.mkdir(parents=True, exist_ok=True)
            args.output.write_bytes(contents)
    except (OSError, ValueError, sqlite3.Error, struct.error) as error:
        parser.error(str(error))

    print(f"{len(data['villages'])} villages and {len(data['segments'])} unique boundary segments")


if __name__ == "__main__":
    main()
