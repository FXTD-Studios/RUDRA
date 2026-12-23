"""RUDRA quality assurance for rendered HDR (2.0 milestone M1, docs/roadmap/RUDRA_HDR_QA_SPEC.md).

Torch-free, like rudra.delivery: numpy and the delivery layer only. The meter is ``rudra.qa.hdr_qa``
(``python -m rudra.qa.hdr_qa --help``); this package imports nothing until it is used.
"""

__all__ = ["hdr_qa"]
