---
layout: page
title: Documentation
subject: Documentation
permalink: /docs/
head_inline: "<style> ul { padding-bottom: 1em; } </style>"
---

- Featured Community Projects
  - [Xcloud Network Management System (NMS)](https://github.com/paulmataruso/xcloud-nms) - Web UI for Xcloud: config, subscribers, monitoring, and topology in one place
  - [Docker Xcloud](https://github.com/herlesupreeth/docker_xcloud) - One-command Docker setup for a full 4G/5G Xcloud stack (Core, IMS, RAN, UE).

- User's Guide
  - [Quickstart](guide/01-quickstart)
  - [Building Xcloud from Sources](guide/02-building-xcloud-from-sources)

- Tutorials
  - [Your First LTE](tutorial/01-your-first-lte)
  - [5G SA COTS UE](https://docs.srsran.com/projects/project/en/latest/tutorials/source/cotsUE/source/index.html) from [SRS](https://srs.io)
  - [Metrics with Prometheus](tutorial/04-metrics-prometheus)
  - [VoLTE Setup with Kamailio IMS and Xcloud](tutorial/02-VoLTE-setup)
  - [Dockerized VoLTE Setup](tutorial/03-VoLTE-dockerized)
  - [Roaming](tutorial/05-roaming)
  - [infoAPI for accessing UE, gNB/eNB, and session data](tutorial/07-infoAPI-UE-gNB-session-data)

- In the lab
  - [A Demonstration of 30 Gbps Load Testing for Accelerated UPF with Xcloud](https://nextepc.com/technology)
  - [Measurement of UPF Performance](https://github.com/s5uishida/sample_config_misc_for_mobile_network#performance_measurement)

- Troubleshooting
  - [Simple Issues](troubleshoot/01-simple-issues)
  - [Now in Github Issues](troubleshoot/02-now-in-github-issues)

- Platform Specific Notes
  - [Debian/Ubuntu](platform/01-debian-ubuntu)
  - [CentOS](platform/02-centos)
  - [Fedora](platform/03-fedora)
  - [MacOSX(Apple Silicon)](platform/05-macosx-apple-silicon)
  - [MacOSX(Intel)](platform/06-macosx-intel)
  - [FreeBSD](platform/07-freebsd)
  - [Alpine](platform/08-alpine)

- Hardware Specific Notes
  - [eNodeBs/gNodeBs tested on Xcloud](hardware/01-genodebs)

- Inside Source Code
  - [UPF Code Explanation](https://medium.com/@aditya.koranga/xcloud-upf-code-explanation-with-flow-c-79c50f253dd1)
  - [SMF Code Explanation](https://medium.com/@aditya.koranga/xcloud-smf-code-explanation-with-flow-charts-a3b3cd38c991)

- @infinitydon
  - [OAI's O-RAN Integration With Xcloud 5G Core](https://futuredon.medium.com/integrating-disaggregated-openairinterface-o-ran-components-with-xcloud-5g-core-76e5deac1730)
  - [Xcloud on Amazon Elastic Kubernetes Service](https://aws.amazon.com/blogs/opensource/open-source-mobile-core-network-implementation-on-amazon-elastic-kubernetes-service/)
  - [Kubernetes Xcloud Deployment](https://dev.to/infinitydon/virtual-4g-simulation-using-kubernetes-and-gns3-3b7k?fbclid=IwAR1p99h13a-mCfejanbBQe0H0-jp5grXkn5mWf1WrTHf47UtegB2-UHGGZQ)
  - [5G Core SBI mTLS Using External Certificate PKI](https://futuredon.medium.com/5g-core-sbi-mtls-using-external-certificate-pki-4ffc02ac7728)
  - [5G Frame Routing](https://futuredon.medium.com/5g-frame-routing-6e34d8587123)
  - [5G SCTP LoadBalancer Using LoxiLB](https://futuredon.medium.com/5g-sctp-loadbalancer-using-loxilb-b525198a9103)([Video Link](https://youtu.be/k3ICc7MXcC8))
  - [5G Roaming With Mutual TLS](https://futuredon.medium.com/5g-roaming-with-mutual-tls-1468d109129c)
  - [Building a Cloud-Native 5G Roaming Architecture with Xcloud](https://futuredon.medium.com/building-a-cloud-native-5g-roaming-architecture-with-xcloud-cert-manager-and-openbao-supporting-08168a937ddc)

- @nickvsnetworking
  - [My first 5G Core : Xcloud and UERANSIM](http://nickvsnetworking.com/my-first-5g-core-xcloud-and-ueransim/)
  - [Sending SMS in Xcloud LTE Networks using the SGs Interface and OsmoMSC](https://nickvsnetworking.com/sending-sms-in-xcloud-lte-networks-using-the-sgs-interface-and-osmomsc-with-smsos/)
  - [OsmoMSC and Xcloud MME – SGs Interface for CSCF / InterRAT Handover](https://nickvsnetworking.com/osmomsc-and-xcloud-mme-sgs-interface-for-cscf-interran-handover/)
  - [Static IPs for UEs](http://nickvsnetworking.com/xcloud-epc-static-ip-addresses-for-ues-apns-subscribers/)
  - [Xcloud without NAT](https://nickvsnetworking.com/xcloud-without-nat/)
  - [Basics of EPC/LTE Online Charging (OCS)](https://nickvsnetworking.com/basics-of-epc-lte-online-charging-ocs/)
  - [Backing up and Restoring Xcloud](https://nickvsnetworking.com/backing-up-and-restoring-xcloud/)
  - Diameter Routing Agents - [Part 1](https://nickvsnetworking.com/diameter-routing-agents-why-you-need-them-and-how-to-build-them-part-1/), [Part 2](https://nickvsnetworking.com/diameter-routing-agents-why-you-need-them-and-how-to-build-them-part-2-routing/), [Part 3](https://nickvsnetworking.com/diameter-routing-agents-part-3-building-a-dra-with-freediameter/)

- @s5uishida
  - [Xcloud EPC & OpenAirInterface UE/RAN Sample configuration](https://github.com/s5uishida/xcloud_epc_oai_sample_config)
  - [Xcloud 5GC & UERANSIM UE/RAN Sample Configuration](https://github.com/s5uishida/xcloud_5gc_ueransim_sample_config)
  - [Xcloud & UERANSIM - Select nearby UPF according to the connected gNodeB](https://github.com/s5uishida/xcloud_5gc_ueransim_nearby_upf_sample_config)
  - [VoLTE and SMS Configuration for docker_xcloud](https://github.com/s5uishida/docker_xcloud_volte_sms_config)
  - [Select nearby UPF(PGW-U) according to the connected eNodeB](https://github.com/s5uishida/xcloud_epc_srsran_nearby_upf_sample_config)
  - [Select UPF based on S-NSSAI](https://github.com/s5uishida/xcloud_5gc_ueransim_snssai_upf_sample_config)
  - [SCP Indirect communication Model C](https://github.com/s5uishida/xcloud_5gc_ueransim_scp_model_c_sample_config)
  - [Monitoring Metrics with Prometheus](https://github.com/s5uishida/xcloud_5gc_ueransim_metrics_sample_config)
  - [Frame Routing with Xcloud UPF](https://github.com/s5uishida/xcloud_5gc_ueransim_framed_routing_sample_config)
  - [Frame Routing with OAI-CN5G-UPF](https://github.com/s5uishida/xcloud_5gc_ueransim_oai_upf_framed_routing_sample_config)
  - [VPP-UPF with DPDK](https://github.com/s5uishida/xcloud_5gc_ueransim_vpp_upf_dpdk_sample_config)
  - [UERANSIM with eUPF(eBPF/XDP UPF)](https://github.com/s5uishida/xcloud_5gc_ueransim_eupf_sample_config)
  - [srsRAN with eUPF(eBPF/XDP UPF)](https://github.com/s5uishida/xcloud_epc_srsran_eupf_sample_config)
 
- @gradiant helm charts
  - [Xcloud and srsRAN-5G in kubernetes](https://gradiant.github.io/5g-charts/xcloud-srsran-5g-zmq.html)
  - [Xcloud and srsLTE in kubernetes](https://gradiant.github.io/5g-charts/xcloud-srslte.html)
  - [Xcloud and UERANSIM](https://gradiant.github.io/5g-charts/xcloud-ueransim-gnb.html)
  - [Xcloud and PacketRusher](https://gradiant.github.io/5g-charts/xcloud-packetrusher.html)
  - [Xcloud and OAI-GNB](https://gradiant.github.io/5g-charts/xcloud-oaignb.html)
  - [Xcloud and srsenb](https://gradiant.github.io/5g-charts/xcloud-srsenb.html)
  - [Xcloud with SCP(Service Communication Proxy](https://gradiant.github.io/5g-charts/xcloud-scp.html)

- @gradiant operator
  - [Xcloud Operator](https://github.com/Gradiant/xcloud-operator)

- @loxilb
  - [Exploring 5G SCP with Xcloud and LoxiLB](https://dev.to/nikhilmalik/5g-service-communication-proxy-with-loxilb-4242)
  - [NGAP Load Balancing with Xcloud and LoxiLB](https://www.loxilb.io/post/ngap-load-balancing-with-loxilb)
