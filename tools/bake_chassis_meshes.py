"""Bake the public simulator's full-robot URDF visuals into a static mesh.
Usage: python3 tools/bake_chassis_meshes.py /path/to/rm_sentry_sim
Requires NumPy. All URDF dimensions are metres; baked coordinates are centimetres.
"""
import json
from pathlib import Path
import struct
import sys
import xml.etree.ElementTree as ET

import numpy as np

CORNERS = ("fl", "fr", "rl", "rr")
NAMES = ("front_left", "front_right", "rear_left", "rear_right")
CAD_WHEELS = (4, 3, 1, 2)
BASIS = np.array([[0, 1, 0], [0, 0, 1], [1, 0, 0]])
STL_DTYPE = np.dtype([("normal", "<f4", 3), ("vertices", "<f4", (3, 3)), ("flags", "<u2")])


def origin(node):
    if node is None:
        return np.eye(3), np.zeros(3)
    x, y, z = map(float, node.get("rpy", "0 0 0").split())
    cx, cy, cz = np.cos([x, y, z])
    sx, sy, sz = np.sin([x, y, z])
    rx = np.array([[1, 0, 0], [0, cx, -sx], [0, sx, cx]])
    ry = np.array([[cy, 0, sy], [0, 1, 0], [-sy, 0, cy]])
    rz = np.array([[cz, -sz, 0], [sz, cz, 0], [0, 0, 1]])
    return rz @ ry @ rx, np.array(list(map(float, node.get("xyz", "0 0 0").split())))


def primitives(shape):
    if shape.tag == "box":
        v = np.array([[-1,-1,-1],[1,-1,-1],[1,1,-1],[-1,1,-1],
                      [-1,-1,1],[1,-1,1],[1,1,1],[-1,1,1]], dtype=float)
        v *= np.array(list(map(float, shape.attrib["size"].split()))) / 2
        faces = [[0,2,1],[0,3,2],[4,5,6],[4,6,7],[0,1,5],[0,5,4],
                 [1,2,6],[1,6,5],[2,3,7],[2,7,6],[3,0,4],[3,4,7]]
        return v[faces]
    if shape.tag != "cylinder":
        raise ValueError(f"Unsupported primitive: {shape.tag}")
    n = 24
    a = np.arange(n) * 2 * np.pi / n
    r, h = float(shape.attrib["radius"]), float(shape.attrib["length"]) / 2
    lo = np.column_stack((r*np.cos(a), r*np.sin(a), np.full(n, -h)))
    hi = lo.copy()
    hi[:, 2] = h
    tris = []
    for i in range(n):
        j = (i + 1) % n
        tris += [[lo[i], lo[j], hi[j]], [lo[i], hi[j], hi[i]],
                 [[0,0,-h], lo[j], lo[i]], [[0,0,h], hi[i], hi[j]]]
    return np.array(tris)


def simplify(tri, pitch):
    # Collapse nearby vertices to their mean, then discard collapsed faces.
    vertices = tri.reshape(-1, 3)
    _, rev, counts = np.unique(np.rint(vertices / pitch).astype(np.int32),
                               axis=0, return_inverse=True, return_counts=True)
    means = np.stack([np.bincount(rev, weights=c) / counts for c in vertices.T], axis=-1)
    faces = rev.reshape(-1, 3)
    keep = (faces[:, 0] != faces[:, 1]) & (faces[:, 1] != faces[:, 2]) & (faces[:, 0] != faces[:, 2])
    faces = faces[keep]
    _, unique = np.unique(np.sort(faces, axis=1), axis=0, return_index=True)
    return means[faces[np.sort(unique)]]


def bake(path, high, output):
    robot = ET.parse(path).getroot()
    parents = {j.find("child").attrib["link"]: j for j in robot.findall("joint")}

    def pose(name):
        if name not in parents:
            return np.eye(3), np.zeros(3)
        joint = parents[name]
        r, t = origin(joint.find("origin"))
        pr, pt = pose(joint.find("parent").attrib["link"])
        return pr @ r, pr @ t + pt

    steer = [f"wheel_yaw_{i}_Link" for i in CAD_WHEELS] if high else [f"{k}_steer" for k in NAMES]
    drive = [f"wheel_{i}_Link" for i in CAD_WHEELS] if high else [f"{k}_wheel" for k in NAMES]
    big_yaw = "big_yaw_Link" if high else "large_yaw_link"
    small_yaw = "small_yaw_Link" if high else "small_yaw_link"
    pitch_link = "pitch_Link" if high else "pitch_link"
    extras = ["radar_L_Link", "radar_R_Link"] if high else []
    links = {link.attrib["name"]: link for link in robot.findall("link")}
    mesh = []
    markers = []
    for name in ["base_link", *steer, *drive, big_yaw, *extras, small_yaw, pitch_link]:
        lr, lt = pose(name)
        if name in steer or name in drive:
            p = BASIS @ lt * 100
            if name in steer:
                # Top cap of the steering motor mount, centered on the steer axis.
                p[1] += 2.8 if high else 3.2
            else:
                # Outer hub face of the drive wheel at exact axle height.
                p[0] += np.sign(p[0]) * 2.4
            markers.append([round(float(n), 3) for n in p])
        for visual in links[name].findall("visual"):
            r, t = origin(visual.find("origin"))
            shape = visual.find("geometry")[0]
            if shape.tag == "mesh":
                f = path.parent.parent / "meshes" / Path(shape.attrib["filename"]).name
                with f.open("rb") as src:
                    src.seek(80)
                    n, = struct.unpack("<I", src.read(4))
                    tri = np.fromfile(src, dtype=STL_DTYPE, count=n)["vertices"]
                    if len(tri) != n:
                        raise ValueError(f"Incomplete STL: {f}")
                tri = simplify(tri, 0.005)
            else:
                tri = primitives(shape)
            p = (tri @ (BASIS @ lr @ r).T + BASIS @ (lr @ t + lt)) * 100
            normals = np.cross(p[:, 1] - p[:, 0], p[:, 2] - p[:, 0])
            length = np.linalg.norm(normals, axis=1)
            ok = length > 1e-7
            mesh.append(np.concatenate([p[ok], np.repeat((normals[ok] / length[ok, None])[:, None, :], 3, axis=1)], axis=2))

    # Gimbal & shooter motor physical anchors (indices 8..13):
    # 8: big yaw (turntable center), 9: small yaw (yaw shaft), 10: pitch (left motor cover),
    # 11: fric left, 12: fric right, 13: dial (front-lower drum feeder above big yaw).
    big_y = float((BASIS @ pose(big_yaw)[1] * 100)[1])
    small_y = float((BASIS @ pose(small_yaw)[1] * 100)[1])
    pitch_y = float((BASIS @ pose(pitch_link)[1] * 100)[1])
    upper_markers = [
        [0.0, big_y + 1.5, 0.0],
        [0.0, small_y + 0.5, 0.0],
        [7.2, pitch_y, 0.0],
        [8.5, pitch_y + 2.5, 9.5],
        [-8.5, pitch_y + 2.5, 9.5],
        [0.0, big_y + 4.8, 9.5],
    ]
    markers.extend([[round(v, 3) for v in pt] for pt in upper_markers])
    geometry = np.concatenate(mesh).astype("<f4")
    name = "cad" if high else "lite"
    (output / f"{name}.meshbin").write_bytes(geometry.tobytes())
    (output / f"{name}.json").write_text(json.dumps(markers, separators=(",", ":")) + "\n")
    print(f"{name}: {len(geometry):,} triangles, {geometry.nbytes:,} bytes")


if __name__ == "__main__":
    root = Path(sys.argv[1]) / "models"
    output = Path(__file__).resolve().parents[1] / "assets" / "chassis"
    output.mkdir(parents=True, exist_ok=True)
    bake(root / "sentry_lite.urdf", False, output)
    bake(root / "sentry_cad" / "urdf" / "sentry_mujoco.urdf", True, output)
